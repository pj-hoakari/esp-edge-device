# esp-edge-device

観測ページへ映像を送る ESP32-S3 カメラ端末のリポジトリ。次の 2 つの端末を扱う。

- `esp_webcam`: USB UVC カメラの映像を常時送る端末。「構成」「クイックスタート」「現在の状態」の節は、この端末について書く。
- `stamps3_camera`: 観測ページの依頼を受けたときだけ JPEG をバーストで送る、
  M5StampS3 Bat の端末。詳細は [`stamps3_camera/README.md`](stamps3_camera/README.md) を参照する。

`esp_webcam` は、USB UVC カメラの MJPEG を ESP32-S3 で受け取り、WebRTC の `jpeg` DataChannel で
観測ページへ送る機器。KiCad による基板設計と ESP-IDF ファームウェアを同じ
リポジトリで管理する。

## 構成

| 項目 | 内容 |
| --- | --- |
| カメラ | USB UVC MJPEG、1280×720、VID:PID `349C:3307` |
| MCU | ESP32-S3-WROOM-1-N16R8（Flash 16MB / PSRAM 8MB） |
| 映像 | JPEG を再圧縮せず `jpeg` DataChannel で送信。映像トラックは使わない |
| シグナリング | tolo-edge-bridge の Firestore。Device Authorization Grant で認可 |
| 設定 | UART0 / Web Serial から NVS へ保存。NVS は既定で暗号化 |
| 診断 | HTTP の診断（80 番）と MJPEG（81 番）、`/rtc-status`、`/log`、`/perf` |

ESP はビューアーを配信しない。観測ページは tolo-web 側を使う。
`viewer-server/` は旧 HTTP シグナリング方式の記録で、現在は使用しない。

## ディレクトリ

| パス | 内容 |
| --- | --- |
| `board/` | KiCad 10 の回路図・基板・専用シンボル |
| `components/esp_webcam_common/` | `esp_webcam` と `stamps3_camera` が共有するファームウェア部品 |
| `esp_webcam/` | ESP-IDF v6.1 ファームウェア |
| `stamps3_camera/` | M5StampS3 Bat 用の ESP-IDF ファームウェア |
| `docs/` | 設計・調査・測定の記録 |
| `viewer-server/` | 旧シグナリングサーバー（未使用） |

## クイックスタート

`PORT` は環境に合わせたシリアルポート名に置き換える。詳細は
[`esp_webcam/README.md`](esp_webcam/README.md) を参照する。

```sh
cd esp_webcam
git submodule update --init --recursive
idf.py set-target esp32s3
idf.py build
python tools/flash_serial.py --port PORT --check
python tools/flash_serial.py --port PORT
```

書き込み後に UART0 または Web Serial で Wi-Fi・シグナリング・クラウド設定を保存し、
`reboot` する。観測ページは
`.../observation/<観測ページのedgeDeviceId>?camera=<ESPのedgeDeviceId>` を開く。

## ドキュメント

- [`docs/README.md`](docs/README.md) — ドキュメント一覧。
- [`esp_webcam/README.md`](esp_webcam/README.md) — ビルド、書き込み、設定、運用。
- [`stamps3_camera/README.md`](stamps3_camera/README.md) — StampS3 端末の構成とバースト観測。
- [`docs/tolo-edge-bridge-20261102.md`](docs/tolo-edge-bridge-20261102.md) —
  Firestore シグナリングと認可。
- [`docs/pcb-review-20261026.md`](docs/pcb-review-20261026.md) — 基板の未解決事項。
- [`docs/jlcpcb-production.md`](docs/jlcpcb-production.md) — JLCPCB 基板製造データの生成と発注条件。
- [`docs/nvs-encryption.md`](docs/nvs-encryption.md) — NVS 暗号化とセキュアビルド。
- [`AGENTS.md`](AGENTS.md) — 開発時のルールとコマンド。

## 現在の状態

- ビルドとホストテストは成功している。
- 実機で Wi-Fi 接続、UVC 受信、DataChannel 経由のカラー HD 映像を確認済み。
- 常時 6fps は未達。5 秒区間で下回る場合がある。詳細は
  [`docs/webrtc-profile-20261101.md`](docs/webrtc-profile-20261101.md)。
- 2026-12-18 に回路図と基板レイアウトを改訂（N16R8、CH340G USB シリアル＋自動リセット、
  USB-C データ兼電源、F1/F2、TPS1117LV33S、SMD の Q1/Q2）。2026-12-27 に M2 取り付け穴 2 ヶ所と
  右下取り付けタブを追加。2026-12-27 に敵対的レビューを踏まえて最適化し、49.6×31.5mm
  （コア 49.6×27.0mm）、両面実装（上面 6・下面 25 の 31 部品）＋取り付け穴 2（基板のみ）＋
  テストパッド 14（基板のみ）、全配線・F.Cu/B.Cu の GND ベタと U2 周囲の局部 +3.3V ベタ。
  ERC 0、DRC 0、未配線 0、回路図等価性 0
  （KiCad 10.0.8）。実機検証は未実施。
  設計上の未解決事項は [`docs/pcb-review-20261026.md`](docs/pcb-review-20261026.md)、
  秋月部品表は [`docs/akizuki-bom.md`](docs/akizuki-bom.md)、
  回路レビューと残る実測項目は
  [`docs/circuit-review-20261218.md`](docs/circuit-review-20261218.md)。
- NVS 暗号化の実機再起動確認、802.1X の全方式、長時間性能は未確認。

## ライセンス

Apache License 2.0。詳細は [`LICENSE`](LICENSE) を参照する。
