import St from 'gi://St';
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Cairo from 'cairo';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

const SOCKET_NAME = 'autoscroll.sock';
const FOLLOW_INTERVAL_MS = 16;
const RECONNECT_DELAY_MS = 1000;
const INDICATOR_SIZE = 34;

export default class AutoscrollOverlayExtension extends Extension {
    enable() {
        this._active = false;
        this._cursorHidden = false;
        this._state = 'idle';
        this._offsetX = 0;
        this._offsetY = 0;
        this._connection = null;
        this._input = null;
        this._reconnectId = 0;
        this._followId = 0;

        this._indicator = new St.Widget({
            reactive: false,
            can_focus: false,
            track_hover: false,
            visible: false,
        });
        this._indicator.set_size(INDICATOR_SIZE, INDICATOR_SIZE);

        this._canvas = new Clutter.Canvas();
        this._canvas.set_size(INDICATOR_SIZE, INDICATOR_SIZE);
        this._canvas.connect('draw', (_canvas, cr, width, height) => {
            this._drawPointer(cr, width, height);
            return true;
        });
        this._indicator.set_content(this._canvas);
        this._canvas.invalidate();

        Main.layoutManager.addChrome(this._indicator, {
            affectsInputRegion: false,
            trackFullscreen: true,
        });

        this._followId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, FOLLOW_INTERVAL_MS, () => {
            if (this._active)
                this._updatePosition();
            return GLib.SOURCE_CONTINUE;
        });

        this._connectSocket();
    }

    disable() {
        this._active = false;
        this._showSystemCursor();

        if (this._followId !== 0) {
            GLib.Source.remove(this._followId);
            this._followId = 0;
        }
        if (this._reconnectId !== 0) {
            GLib.Source.remove(this._reconnectId);
            this._reconnectId = 0;
        }

        this._closeStream();

        if (this._indicator) {
            Main.layoutManager.removeChrome(this._indicator);
            this._indicator.destroy();
            this._indicator = null;
        }
        this._canvas = null;
    }

    _socketPath() {
        const runtimeDir = GLib.getenv('XDG_RUNTIME_DIR');
        if (!runtimeDir)
            throw new Error('XDG_RUNTIME_DIR is not set');
        return `${runtimeDir}/${SOCKET_NAME}`;
    }

    _connectSocket() {
        this._closeStream();

        let address;
        try {
            address = new Gio.UnixSocketAddress({path: this._socketPath()});
        } catch (err) {
            this._scheduleReconnect();
            return;
        }

        const client = new Gio.SocketClient();
        client.connect_async(address, null, (_client, res) => {
            try {
                if (!this._indicator)
                    return;

                this._connection = client.connect_finish(res);
                this._input = new Gio.DataInputStream({
                    base_stream: this._connection.get_input_stream(),
                    close_base_stream: true,
                });
                this._readLoop();
            } catch (err) {
                this._scheduleReconnect();
            }
        });
    }

    _readLoop() {
        if (!this._input)
            return;

        this._input.read_line_async(GLib.PRIORITY_DEFAULT, null, (_stream, res) => {
            try {
                if (!this._input)
                    return;
                const [line] = this._input.read_line_finish_utf8(res);
                if (line === null)
                    throw new Error('socket closed');
                this._handleLine(line.trim());
                this._readLoop();
            } catch (err) {
                this._setState('idle', 0, 0);
                this._closeStream();
                this._scheduleReconnect();
            }
        });
    }

    _handleLine(line) {
        if (!line)
            return;

        const parts = line.split(/\s+/);
        const state = parts[0] ?? 'idle';
        const offsetX = Number.parseInt(parts[1] ?? '0', 10) || 0;
        const offsetY = Number.parseInt(parts[2] ?? '0', 10) || 0;
        this._setState(state, offsetX, offsetY);
    }

    _setState(state, offsetX, offsetY) {
        this._state = state;
        this._offsetX = offsetX;
        this._offsetY = offsetY;

        const shouldShow = state !== 'idle';
        this._active = shouldShow;

        if (!this._indicator)
            return;

        if (shouldShow) {
            this._hideSystemCursor();
            this._updatePosition();
            this._indicator.show();
            this._canvas?.invalidate();
        } else {
            this._indicator.hide();
            this._showSystemCursor();
        }
    }

    _updatePosition() {
        if (!this._indicator)
            return;

        const [x, y] = global.get_pointer();
        const px = Math.round(x - 2);
        const py = Math.round(y - 2);
        this._indicator.set_position(px, py);
    }

    _hideSystemCursor() {
        if (this._cursorHidden)
            return;
        global.display.set_cursor(Meta.Cursor.BLANK);
        this._cursorHidden = true;
    }

    _showSystemCursor() {
        if (!this._cursorHidden)
            return;
        global.display.set_cursor(Meta.Cursor.DEFAULT);
        this._cursorHidden = false;
    }

    _closeStream() {
        if (this._input) {
            try {
                this._input.close(null);
            } catch (err) {
                // ignore close errors
            }
            this._input = null;
        }
        if (this._connection) {
            try {
                this._connection.close(null);
            } catch (err) {
                // ignore close errors
            }
            this._connection = null;
        }
    }

    _scheduleReconnect() {
        if (this._reconnectId !== 0 || !this._indicator)
            return;

        this._reconnectId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, RECONNECT_DELAY_MS, () => {
            this._reconnectId = 0;
            this._connectSocket();
            return GLib.SOURCE_REMOVE;
        });
    }

    _drawPointer(cr, _width, _height) {
        cr.setOperator(Cairo.Operator.CLEAR);
        cr.paint();
        cr.setOperator(Cairo.Operator.OVER);

        const isScrolling = this._state === 'scrolling';
        const fill = isScrolling
            ? [0.10, 0.72, 0.90, 0.92]
            : [0.98, 0.79, 0.14, 0.90];
        const stroke = [0.08, 0.08, 0.08, 0.95];

        cr.moveTo(4, 2);
        cr.lineTo(4, 30);
        cr.lineTo(11, 23);
        cr.lineTo(16, 33);
        cr.lineTo(21, 30);
        cr.lineTo(16, 20);
        cr.lineTo(30, 20);
        cr.closePath();

        cr.setSourceRGBA(fill[0], fill[1], fill[2], fill[3]);
        cr.fillPreserve();

        cr.setSourceRGBA(stroke[0], stroke[1], stroke[2], stroke[3]);
        cr.setLineWidth(1.5);
        cr.stroke();

        if (isScrolling) {
            const dx = Math.max(-10, Math.min(10, Math.trunc(this._offsetX / 24)));
            const dy = Math.max(-10, Math.min(10, Math.trunc(this._offsetY / 24)));
            if (dx !== 0 || dy !== 0) {
                cr.moveTo(7, 6);
                cr.lineTo(7 - dx, 6 - dy);
                cr.setSourceRGBA(0.10, 0.72, 0.90, 0.65);
                cr.setLineWidth(1.3);
                cr.stroke();
            }
        }
    }
}
