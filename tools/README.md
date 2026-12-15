# 调试工具

## 离线预览

macOS默认原生运行。安装Xcode Command Line Tools后，在项目根目录执行以下命令。首次使用时把SSH地址换成自己的设备。

```sh
brew install cmake freetype jpeg-turbo sdl3
python3 tools/preview.py --fonts-from root@192.168.8.1 --window apps
```

工具从设备读取Noto Sans CJK常规体、粗体和DejaVu Sans，校验SHA-256后缓存到 `out/preview/fonts/`。以后直接运行 `python3 tools/preview.py --window apps`，更换字体时再加 `--fonts-from`。窗口和截图共用页面、操作序列和本地API数据。原生预览用于调试界面，实际通话、拍照和系统设置需要在设备上验证。

| 操作 | 输入 |
| --- | --- |
| 点击、滑动 | 鼠标左键点击、拖动 |
| 导航、确认、返回 | 方向键、Enter、Esc或右键 |
| 菜单、电源 | Tab、空格 |
| 拨号、热点 | C、H |
| 拨号键盘 | 数字、Shift+8、Shift+3 |
| 保存当前画面 | Cmd+S，使用 `-o` 指定路径 |

### 离线截图

省略 `--window` 即可生成PNG。Linux使用与 `build.py` 相同的Docker环境，macOS也可加 `--docker` 使用该环境。

```sh
python3 tools/preview.py phone tap:72,391 -o out/history.png
python3 tools/preview.py --no-build phone tap:72,391 key:ok -o out/redial.png
python3 tools/preview.py --no-build settings key:down key:ok -o out/settings.png
python3 tools/preview.py --no-build hotspot --sleeping -o out/sleep.png
python3 tools/preview.py --no-build overview swipe:260,240,50,240 -o out/swipe.png
python3 tools/preview.py --no-build apps --profile e5 --size 240x320 -o out/apps.png
```

默认输出到 `out/preview/screen.png`，尺寸为 320×480，机型为 `lym10k`。默认增量编译，改动 C 代码后需要重新编译。只换数据、尺寸或操作时可用 `--no-build`。原生预览沿用本机时区。Docker预览在断网容器内运行，时区取环境变量 `TZ`，默认UTC+8。

用 `--help` 查看页面名。页面后按顺序写 `tap:X,Y`、`swipe:X1,Y1,X2,Y2`、`key:名称` 或 `wait:毫秒`。每次操作后推进 400 毫秒动画时间。按键支持 `up down left right ok back menu call hotspot`、数字、`*` 和 `#`。坐标按实际预览尺寸填写。

用 `--data 文件.json` 覆盖[示例数据](preview/default.json)中的指定接口，每个接口整体替换。GET 使用去掉 `/api` 的路径，保留查询字符串。POST 使用 `POST /路径`，ubus 使用 `对象 方法`。缺少响应时返回 404。将 `/plugins/phone/history` 设为 `null` 可预览旧固件的拨号页。

```json
{
  "/status": {
    "screen": {"lang": "en", "ui_size": "large", "ui_theme": "light", "nav_bar": false},
    "wifi": {"ssid": "Preview", "enabled": true, "up": true}
  }
}
```

预览使用项目的 LVGL 页面和输入处理。后端响应来自本地文件，UCI 和硬件服务不可用，适合检查布局、焦点和页面跳转。亮灭屏、相机取景和实际通信需要在设备上验证。

## 设备调试

在电脑上通过 SSH 操作设备：截图、录屏、模拟触摸和按键、部署。需要 Python 3 和能免密登录设备的 `ssh`。

| 文件 | 运行位置 | 作用 |
| --- | --- | --- |
| `e5.py` | 电脑 | 命令入口 |
| `e5input.py` | 设备 | 向 evdev 写入触摸和按键事件、统计报点频率；由 `e5.py` 自动上传到 `/tmp` |

设备默认为 `root@192.168.9.1`，可用环境变量 `E5_HOST` 或 `--host` 指定：

```sh
E5_HOST=root@192.168.8.1 tools/e5.py shot
```

## 命令

| 命令 | 作用 |
| --- | --- |
| `shot [FILE]` | 截图，默认保存为 `screen-时间.png` |
| `record start` | 开始录屏（同时长按音量加减，再确认），最长一分钟 |
| `record stop` | 停止录屏 |
| `record pull [FILE]` | 下载 `/tmp/record.mov` |
| `tap X Y` | 点击，坐标为屏幕像素（320×480） |
| `swipe X1 Y1 X2 Y2` | 滑动；`--ms` 移动时长（默认 300），`--rate` 每秒报点数（默认 60），`--hold` 到达终点后停留的毫秒数 |
| `swipe ... --shot FILE` | 手指停在终点、尚未抬起时截图 |
| `key NAME[+NAME]` | 按键；`+` 连接的键同时按下，`--ms` 按住时长（默认 80） |
| `wake` | 熄屏时点亮 |
| `unlock` | 点亮并上滑解锁 |
| `touchrate [--seconds N]` | 统计触摸屏报点间隔，运行期间用手指在屏幕上滑动 |
| `deploy` | 运行 `build.py`，安装到设备并重启界面 |

按键名：`power` `volup` `voldown` `ok` `up` `down` `left` `right` `back` `menu` `call` `hotspot` `0`–`9` `star` `pound`。
触摸屏和按键所在的输入设备按其声明的能力查找，不依赖 event 编号。

截图和录屏由界面程序自身完成，只在 LVGL 界面运行时可用。

## 示例

```sh
tools/e5.py unlock
tools/e5.py swipe 260 300 120 300 --ms 250 --shot mid.png   # 翻页途中的画面
tools/e5.py key volup+voldown --ms 1000                     # 长按组合键
tools/e5.py record start && tools/e5.py key right && tools/e5.py record stop && tools/e5.py record pull
```
