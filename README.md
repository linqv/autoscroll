# autoscroll

`autoscroll` 是一个 Linux 全局自动滚屏工具：按中键进入滚屏待机，移动鼠标即可持续滚动页面，再次点击可退出。

适合阅读长文档、代码、网页等场景，减少频繁滚轮操作。

Wayland 提示：

- 在 Wayland 下，获取全局鼠标绝对位置本身较困难
- 除 GNOME（Mutter）外，很多合成器会限制或固定指针位置读取
- KDE 侧相关能力仍在开发推进中
- 在 GNOME 上可通过 GNOME Shell Extension 暴露的 `global.get_pointer()` 获取鼠标位置
- GNOME 需要在扩展管理中手动启用本扩展，UI 才会显示

## 快速安装（两种方式）

### 方式 1：标准安装（通用但wayland下指针位置固定）

```bash
./install.sh
```

### 方式 2：GNOME 扩展安装（GNOME推荐选这个，指针会跟随鼠标）

```bash
./install-gnome.sh
```

说明：第一种使用核心守护进程（可选 X11 UI）；第二种会安装 GNOME Shell Extension 作为 UI 通道。

## 主要特性

- 中键切换滚屏状态：`IDLE -> ARMED -> SCROLLING`
- 滚动速度随位移变化，支持细腻低速与高速滚动
- 支持高精度滚轮事件（更平滑）
- 支持自然滚动、方向锁定、水平滚动
- 支持 systemd 用户服务开机自启
- 可选 UI：X11 悬浮指针 UI 或 GNOME 扩展

## 基础依赖

核心构建依赖只需要明确一点：

- `make`（`install.sh` 内部通过 `make` 完成构建）

### 权限与组要求

- 当前用户必须属于 `input` 组（安装脚本会强制检查）
- 需允许加载 udev 规则并访问 `uinput`

### 可选依赖（UI）

- X11 悬浮 UI（`autoscroll-ui`）需要 3 个开发包：`x11`、`xext`、`xfixes`
- 缺少这些包时，安装脚本会跳过 UI 客户端，仅安装核心守护进程（不影响核心滚屏功能）
- GNOME 模式需要：GNOME Shell + `gnome-extensions` 命令

常见发行版 UI 依赖安装示例：

```bash
# Debian / Ubuntu
sudo apt install libx11-dev libxext-dev libxfixes-dev gnome-shell-extension-manager

# Fedora
sudo dnf install libX11-devel libXext-devel libXfixes-devel gnome-extensions-app

# Arch Linux
sudo pacman -S libx11 libxext libxfixes gnome-shell-extensions
```

验证 X11 UI 依赖（pkg-config）：

```bash
pkg-config --exists x11 xext xfixes && echo "X11 UI deps: ok"
```

### 安装前自检（最小）

```bash
command -v make
```

## 快速开始

### 1) 安装

```bash
./install.sh
```

安装完成后会自动：

- 构建并安装 `autoscroll` 到 `/usr/local/bin/`
- 写入 udev 规则（允许访问 `uinput`）
- 安装并启动用户服务 `autoscroll.service`

### 2) 立即检查

```bash
systemctl --user status autoscroll.service --no-pager
```

### 3) 日常使用

- 单击中键：进入待机（ARMED）
- 移动鼠标：进入滚屏（SCROLLING）
- 点击鼠标（默认）：退出滚屏回到空闲

## 常用命令

查看服务状态：

```bash
systemctl --user status autoscroll.service --no-pager
```

查看日志：

```bash
journalctl --user -u autoscroll.service -n 50 --no-pager
```

实时看日志：

```bash
journalctl --user -u autoscroll.service -f
```

卸载：

```bash
./uninstall.sh
```

卸载并清理配置：

```bash
./uninstall.sh --purge-config
```

## 配置说明

配置文件路径：`~/.config/autoscroll/autoscroll.toml`

示例模板：`config/autoscroll.toml`

配置文件采用 TOML 格式，主要包含 3 个段：

- `[device]`：选择目标鼠标设备（名称匹配或直接指定 `/dev/input/event*`）
- `[scroll]`：调节滚动手感（速度、曲线、死区、刷新率、方向锁）
- `[behavior]`：控制交互行为（点击退出、自然滚动、水平滚动、中键透传）

配置项写错或超出范围时，程序会在日志中给出告警，并回退到安全默认值。

常用项：

- `[scroll].sensitivity`：滚动强度（默认 `0.17`）
- `[scroll].exponent`：速度曲线指数（默认 `1.25`）
- `[scroll].dead_zone`：触发滚屏前的位移阈值（默认 `2`）
- `[scroll].tick_rate`：刷新频率 Hz（默认 `125`）
- `[scroll].direction_lock`：是否锁定首次滚动方向（默认 `false`）
- `[behavior].natural_scroll`：自然滚动（默认 `false`）
- `[behavior].horizontal`：是否允许水平滚动（默认 `true`）
- `[behavior].suppress_middle_click`：是否吞掉中键点击（默认 `true`）

修改配置后，重启服务生效：

```bash
systemctl --user restart autoscroll.service
```

## UI 选项

### X11 悬浮 UI（默认尝试构建）

当系统安装了 `x11/xext/xfixes` 开发包时，会构建并安装 `autoscroll-ui`，对应服务：

```bash
systemctl --user status autoscroll-ui.service --no-pager
```

如果不需要 UI，可安装时禁用：

```bash
AUTOSCROLL_DISABLE_UI=1 ./install.sh
```

### GNOME 扩展 UI



安装 GNOME 模式（会安装核心守护进程并启用扩展）：

```bash
./install-gnome.sh
```

卸载 GNOME 模式：

```bash
./uninstall-gnome.sh
```

仅删除扩展、保留核心：

```bash
./uninstall-gnome.sh --keep-core
```

## 常见问题

### 用户不在 `input` 组

安装时若报错，请执行：

```bash
sudo usermod -aG input $USER
```

然后注销并重新登录。

### 服务启动失败

优先查看：

```bash
systemctl --user status autoscroll.service --no-pager
journalctl --user -u autoscroll.service -n 100 --no-pager
```

### 与其他鼠标增强工具冲突

请先停用类似工具后再安装/运行，例如 `imwheel`、`keyd`、`input-remapper`。

## 开发者补充

- 构建与测试细节、代码规范见 `AGENTS.md`
- 本 README 侧重最终用户使用说明
