# ESPclaw1 OTA 固件服务器

简单的上位机 HTTP 固件服务器，只用 Python 标准库实现，无需安装第三方依赖。

## 创建/使用虚拟环境

```bash
cd /home/syllex23/Workspace/VSCODE/ESPclaw1
python3 -m venv script/.venv
source script/.venv/bin/activate
```

`.venv/` 已加入根目录 `.gitignore`。

## 启动

```bash
# 默认监听 0.0.0.0:8000，固件目录为 script/firmware（自动创建）
python script/ota_server.py

# 自定义端口/目录；--token 会要求上传时带 X-Upload-Token 头
python script/ota_server.py --port 8080 --dir script/firmware --token secret
```

启动后会打印本机 IP、设备端 `ota ...` 命令和上传命令。

## 接口

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/` | 固件列表页面 |
| GET | `/api/firmwares` | 固件元数据列表（project/version/size/sha256/url） |
| GET | `/latest.json` | 最新固件清单 |
| GET | `/firmware/<name>.bin` | 下载固件 |
| PUT / POST | `/api/upload/<name>.bin` | 上传固件（原始二进制 body，可选 `X-Upload-Token`） |

## 发布固件

```bash
# 方式 1：直接放入固件目录
cp build/cccesp.bin script/firmware/cccesp.bin

# 方式 2：通过 HTTP 上传
curl -X PUT --data-binary @build/cccesp.bin \
  http://127.0.0.1:8000/api/upload/cccesp.bin
```

## 设备端升级

设备需要和 PC 在同一 WiFi，并先开启 `CONFIG_CLAWBOT_OTA_ALLOW_HTTP=y`
（`idf.py menuconfig` → `ClawBot Configuration` → `Allow plain HTTP OTA downloads`）后重新编译烧录：

```text
ClawBot> wifi sta <ssid> <pass>
ClawBot> ota http://<PC_IP>:8000/firmware/cccesp.bin
```

只使用 https 时不需要开启 HTTP 开关，直接给 `ota https://...` 地址即可。
