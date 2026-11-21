# stamps3_camera

M5StampS3 Bat（M5STACK-S015）に Stamp-AddOn Cam3660（M5STACK-A182、OV3660）を付けた構成で、1280×720 の JPEG を `esp_webcam` と同じ `jpeg` DataChannel（JPG1 形式）で観測ページへ送るファームウェア。
観測ページのバースト観測は、この JPEG の流れから一定間隔でフレームを取り出して推論する。

送信（`main.c`）、認可、Edge Bridge 経由の Firestore シグナリング、シリアルでのネットワーク・クラウド設定、802.1X/EAP は `../esp_webcam/main/` のソースをそのまま使う。
StampS3 固有のコードは `main/` の 2 ファイルである。

| ファイル | 役割 |
|---|---|
| `main/stamps3_main.c` | 起動順序（NVS、シリアル設定、カメラ、Wi-Fi、WebRTC） |
| `main/camera_ov3660.c` | esp32-camera で OV3660 から 720p の JPEG を取り込み、寸法と構造を検証して最新の 1 枚を `camera_read_frame` に渡す |

`esp_webcam` の HTTP 診断（`/status`、`/rtc-status`、`/stream` など）は載せていない。
状態は `logs on` で出るログで見る（`camera: captured ... fps` と `webcam: sent ... frames`）。

## 対象と前提

- ボード: M5StampS3 Bat（ESP32-S3-PICO-1、Flash 8MB、PSRAM 8MB Octal）
- カメラ: OV3660、XCLK 20MHz、JPEG 画質 12（`menuconfig` の StampS3 camera で変更する）
- ESP-IDF v6.1、esp32-camera 2.1.9
- コンソール: USB-C の USB Serial/JTAG
- パーティション表は `../esp_webcam/partitions.csv` を使う

カメラのピンは次のとおり。PWDN=Low、RESET=High にして 500ms 待ってから初期化する。

| 信号 | GPIO |
|---|---|
| XCLK | 46 |
| SCCB SDA / SCL | 48 / 47 |
| D0–D7 | 21, 18, 16, 15, 14, 12, 38, 40 |
| VSYNC / HREF / PCLK | 42 / 17 / 13 |
| PWDN / RESET | 39 / 41 |

出典: [A182 PinMap](https://docs.m5stack.com/en/products/sku/A182)、[ESPHome 設定例](https://docs.m5stack.com/en/homeassistant/cameras/stamp_addon_cam3660)

## ビルドと書き込み

`stamps3_camera` は `../esp_webcam` を参照するので、Docker ではリポジトリ直下をマウントする。

```sh
git -C esp_webcam submodule update --init --recursive vendor/esp-webrtc-solution
docker run --rm -v "$PWD":/project -w /project/stamps3_camera espressif/idf:v6.1 idf.py set-target esp32s3 build
cd stamps3_camera/build
esptool --chip esp32s3 -p /dev/cu.usbmodem101 -b 460800 write-flash "@flash_args"
```

別のファームウェアが入っていた本体には、`nvs` と `nvs_keys` に暗号化と無関係なデータが残っている。
初回は `esptool --chip esp32s3 -p /dev/cu.usbmodem101 erase-flash` で全消去してから書き込んだ。

書き込みに応答しないときは、G0 ボタンを押したまま USB-C を抜き差ししてダウンロードモードにする。

## 設定

USB-C のシリアルで行う。コマンドは `esp_webcam` と同じで、`help` で一覧を出す。
通常の Wi-Fi は `wifi`、802.1X は `eap` と `credential` で設定する。
Web Serial による管理 UI からのプロビジョニングも同じポートで行う。

## 確認したこと（2026-11-21）

- 起動、Octal PSRAM、NVS の暗号化、USB Serial/JTAG でのコンソール操作
- `protocols` で EAP-TLS、PEAP、TTLS（EAP、MSCHAPv2、MSCHAP、PAP、CHAP）と WPA/WPA2/WPA3/Suite-B が使えること、Web Serial の JSON（`status`）に応答すること
- OV3660 から 1280×720 の JPEG を約 17fps で取得し、寸法検証で捨てたフレームが 0 枚（1 枚約 31KB、場面で変わる）
- WPA2 Personal の Wi-Fi に接続し、接続中も取得が約 17fps で続く

- ローカルの tolo 環境（実物の IdP、Edge Bridge、Firebase Emulator、tolo-web develop）と HTTP を許可した開発用ビルドで、Device Authorization の承認、Firestore シグナリング、観測ページへの `jpeg` DataChannel での送信。送信は約 9fps（1 枚約 33KB、約 2.4Mbps）で、ACK は送信数とほぼ一致し、取りこぼしは 2.5 分で 1 枚。観測ページの再読み込み後は約 2.5 秒で再接続した

- ステージング（`test.tolo.mercuryksm.net`）と通常のビルド（HTTPS 必須）で、Device Authorization の承認、`edge.tolo.mercuryksm.net` の Edge Bridge と Firestore を使ったシグナリング、観測ページへの送信（2026-11-21）。送信は約 9.8fps、取りこぼしは 85 秒で 2〜4 枚。送信中に `event_access` の更新と Firebase トークンの再発行が起きても止まらず、観測ページの再読み込み後は約 8 秒で再接続した。内部 RAM の空きの最小値は約 40KB

- 通常のビルドで、ステージングに接続したまま 30 分間無操作で動かし、再起動・panic・警告がなく、`event_access` の更新を 2 回経ても Wi-Fi・クラウドの設定と承認が残ることを確かめた（2026-11-21）

## 確かめていないこと

- 802.1X/EAP のアクセスポイントへの接続（設定項目とビルドは `esp_webcam` と同じ）
- バッテリー駆動時の消費電力と発熱

## 既知の問題

開発用ビルド（HTTP を許可）から通常のビルドへ書き換えると、保存済みの `http://` のシグナリング URL が不正とみなされ、同じ設定に入っている Wi-Fi の SSID とパスワードも読み込まれない。書き換えたら設定し直す。

通信が止まっている間にトークンの更新が始まり、そのまま再起動すると、起動時に `refresh was interrupted; reapproval required` となって再承認が要る。

ICE が成立しないセッションの peer を開いたままにすると、Wi-Fi の接続を保ったまま、ゲートウェイにも Mac にも届かなくなることがあった（3 回。いずれも peer を開いてから 30〜40 秒後）。
peer が STUN を送り続けたためとみているが、原因は確かめていない。
`main.c` は、offer から 30 秒たっても DataChannel が開いていない peer を閉じる。
開発用ビルドとローカル環境で、ICE が成立しないセッションが 4 回続いても通信が止まらないことを確かめた。
30 秒で閉じることの余裕と、通常のビルドで ICE が成立しない場合は確かめていない。

内部 RAM は、Wi-Fi・lwIP・mbedTLS のバッファを PSRAM に置く設定（`sdkconfig.defaults`）で、接続中の空きの最小値が約 15KB から約 40KB に増えた。この設定だけでは通信断は止まらなかった。
