# stamps3_camera

M5StampS3 Bat（M5STACK-S015）に Stamp-AddOn Cam3660（M5STACK-A182、OV3660）を付けた構成で、観測ページの依頼を受けたときだけ 1280×720 の JPEG をバーストで送るファームウェア。
JPEG は `esp_webcam` と同じ `jpeg` DataChannel（JPG1 形式）で送るが、常時は送らない。

認可、Edge Bridge 経由の Firestore シグナリング、シリアルでのネットワーク・クラウド設定、802.1X/EAP は `../esp_webcam/main/` のソースをそのまま使う。
送信は `esp_webcam/main/main.c` を使わず、StampS3 固有の `main/burst_sender.c` が受け持つ。

| ファイル | 役割 |
|---|---|
| `main/stamps3_main.c` | 起動順序（NVS、シリアル設定、カメラ、Wi-Fi、WebRTC） |
| `main/camera_ov3660.c` | esp32-camera で OV3660 から 720p の JPEG を取り込み、寸法と構造を検証して最新の 1 枚を `camera_read_frame` に渡す |
| `main/burst_sender.c` | WebRTC の peer を持ち、依頼に応じてバーストを送る |
| `main/burst.c` | 依頼の解析とバーストの撮影時刻の管理（ホストテストあり） |
| `main/local_signaling.c` | 開発用。LAN の HTTP で SDP offer を受ける |
| `tools/burst_console.py` | 開発用。観測ページの代わりにバーストを依頼して検証する |

## バースト観測の DataChannel 契約

観測ページが作る `control`（reliable、ordered）と、ESP が作る `jpeg`（unordered、寿命 500ms の部分再送）の 2 本を使う。
依頼と完了通知は取りこぼすと先に進めないので `control` に載せ、フレームは従来どおり `jpeg` に載せる。

| 向き | チャネル | メッセージ | 意味 |
|---|---|---|---|
| ページ → ESP | `control` | `BURST:<id>:<枚数>:<間隔ms>` | バーストの依頼。枚数 1〜10、間隔 100〜2000ms。バースト中の依頼は無視する |
| ページ → ESP | `control` | `PING` | 生存通知。3 秒ごとに、バーストを回すスケジューラとは別のタイマーで送る |
| ESP → ページ | `jpeg` | JPG1 の断片 | 1 枚目は依頼の直後、以降は依頼時刻から `間隔ms` ごと。フレーム ID はバーストをまたいで増え続ける |
| ページ → ESP | `jpeg` | `ACK:<フレーム ID>` | 従来どおり。組み立てたフレームごとに返す |
| ESP → ページ | `control` | `END:<id>:<送った枚数>:<最初のフレーム ID>:<最後のフレーム ID>` | バーストの完了。最後のフレームを送り終えてから送る。送った枚数が 0 のときフレーム ID は 0 |

- ESP は、ページからのメッセージ（`PING`、`BURST`、`ACK`）が 20 秒途絶えると peer を閉じる。不意に消えたページの後、次のページが接続できるまで最長でこの時間かかる（cloud_signaling は peer が生きている間は新しいセッションを探さない）。
- 撮影の時刻に新しいフレームが取れない、または送信が 250ms を超えた枚は送らず、`END` の枚数が減る。
- `jpeg` の断片は、送ってから `CONFIG_STAMPS3_JPEG_LIFETIME_MS`（既定 500ms）の間だけ再送する。0 にすると各断片を 1 回だけ送る。届いた枚数と `END` の枚数の差が取りこぼしである。
- 識別子 `<id>` はページが決める。ESP は `END` で返すだけで、重複の検査はしない。
- `jpeg` が開く前やバースト中の依頼には何も返さない。ページは `END` を待つ時間に上限を設ける。
- `END` と最後のフレームは別のチャネルなので、到着順は保証されない。ページはフレーム ID が `END` の範囲に入るかでバーストへの帰属を決め、`END` の後に範囲内のフレームが届いても受け取る。
- センサーはバーストの間も止めず、約 17fps で取り込み続ける。送るのは依頼された枚だけである。

この契約に合わせた tolo-web の観測ページはまだない。
現行の観測ページはこのファームウェアに接続しても依頼を送らないので、フレームが届かず約 12 秒ごとに再接続する。

`esp_webcam` の HTTP 診断（`/status`、`/rtc-status`、`/stream` など）は載せていない。
状態は `logs on` で出るログで見る（`camera: captured ... fps` と `burst: burst ... done`）。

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

## tolo-web なしでの検証

`sdkconfig.local.defaults` で `CONFIG_STAMPS3_LOCAL_SIGNALING` を有効にしたビルドは、クラウドシグナリングを止め、80 番の `POST /offer` で SDP offer を受けて answer を返す。
認可を経ずに LAN から接続できるので、開発時だけ使う。
Wi-Fi・クラウドの設定と承認は NVS に残り、通常のビルドを書き戻せば元に戻る。

```sh
docker run --rm -v "$PWD":/project -w /project/stamps3_camera espressif/idf:v6.1 \
  idf.py -B build-local -D SDKCONFIG=build-local/sdkconfig \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.local.defaults' set-target esp32s3 build
cd stamps3_camera/build-local
esptool --chip esp32s3 -p /dev/cu.usbmodem101 -b 460800 write-flash "@flash_args"
cd ..
uv run --with aiortc python tools/burst_console.py <ESP の IPv4> --silence --save /tmp/burst-frames
```

`burst_console.py` は観測ページの役で、`control` と `jpeg` を開き、JPG1 を組み立てて ACK を返し、待機中は `PING` を送る。
次を確かめ、1 つでも外れたら終了コードが 1 になる。

- 依頼の前にフレームが届かない
- 依頼ごとに指定の枚数が届き、ESP の送信時刻の間隔の中央値が指定の ±50ms に入る
- 依頼の間の待機中（既定 15 秒）にフレームが届かず、待機の後のバーストも届く
- 届いたフレームの ID が `END` の範囲に入る
- バースト中の別の依頼は無視される
- `--silence` のとき、`PING` を 23 秒（`--silence-wait`）止めると ESP が peer を閉じ、新しい offer で再びバーストできる

ESP の IPv4 はシリアルの `show` で確かめる。
枚数・間隔・回数・待機時間・`PING` の間隔は `--count`、`--interval`、`--bursts`、`--idle`、`--ping-every` で変える。
最後に、依頼・送信・受信の枚数の合計を出す。

取りこぼしの比較には、Mac の dummynet で ESP からの UDP に損失を入れる（sudo が要る）。

```sh
echo "dummynet in quick proto udp from <ESP の IPv4> to any pipe 1" > /tmp/burst-loss.rules
sudo dnctl pipe 1 config plr 0.05
sudo pfctl -a com.apple/burst-loss -f /tmp/burst-loss.rules
sudo pfctl -E
uv run --with aiortc python tools/burst_console.py <ESP の IPv4> --bursts 10 --idle 1
sudo pfctl -a com.apple/burst-loss -F all && sudo dnctl -q flush && sudo pfctl -X <pfctl -E が出したトークン>
```

バーストのロジックのホストテストはリポジトリ直下で実行する。

```sh
cc -std=c11 -Wall -Wextra -Werror stamps3_camera/tests/burst_test.c stamps3_camera/main/burst.c -o /tmp/burst_test && /tmp/burst_test
```

## 設定

USB-C のシリアルで行う。コマンドは `esp_webcam` と同じで、`help` で一覧を出す。
通常の Wi-Fi は `wifi`、802.1X は `eap` と `credential` で設定する。
Web Serial による管理 UI からのプロビジョニングも同じポートで行う。

## 確認したこと（2026-11-21）

2026-11-21 の項目は、常時送信していたときの送信（`esp_webcam/main/main.c`）での結果である。

- 起動、Octal PSRAM、NVS の暗号化、USB Serial/JTAG でのコンソール操作
- `protocols` で EAP-TLS、PEAP、TTLS（EAP、MSCHAPv2、MSCHAP、PAP、CHAP）と WPA/WPA2/WPA3/Suite-B が使えること、Web Serial の JSON（`status`）に応答すること
- OV3660 から 1280×720 の JPEG を約 17fps で取得し、寸法検証で捨てたフレームが 0 枚（1 枚約 31KB、場面で変わる）
- WPA2 Personal の Wi-Fi に接続し、接続中も取得が約 17fps で続く

- ローカルの tolo 環境（実物の IdP、Edge Bridge、Firebase Emulator、tolo-web develop）と HTTP を許可した開発用ビルドで、Device Authorization の承認、Firestore シグナリング、観測ページへの `jpeg` DataChannel での送信。送信は約 9fps（1 枚約 33KB、約 2.4Mbps）で、ACK は送信数とほぼ一致し、取りこぼしは 2.5 分で 1 枚。観測ページの再読み込み後は約 2.5 秒で再接続した

- ステージング（`test.tolo.mercuryksm.net`）と通常のビルド（HTTPS 必須）で、Device Authorization の承認、`edge.tolo.mercuryksm.net` の Edge Bridge と Firestore を使ったシグナリング、観測ページへの送信（2026-11-21）。送信は約 9.8fps、取りこぼしは 85 秒で 2〜4 枚。送信中に `event_access` の更新と Firebase トークンの再発行が起きても止まらず、観測ページの再読み込み後は約 8 秒で再接続した。内部 RAM の空きの最小値は約 40KB

- 通常のビルドで、ステージングに接続したまま 30 分間無操作で動かし、再起動・panic・警告がなく、`event_access` の更新を 2 回経ても Wi-Fi・クラウドの設定と承認が残ることを確かめた（2026-11-21）

- ローカルシグナリングのビルドと `burst_console.py --silence --idle 12` で、上の検証項目がすべて通ること（2026-11-22）。5 枚・300ms の依頼に 4 回とも 5 枚が届き、ESP の送信時刻の間隔の中央値は 299〜300ms、1 枚約 26KB。待機中の送信は 0 枚で、内部 RAM の空きの最小値は約 65KB
- 同じ構成で `--bursts 8 --idle 2` とし、Mac での到着間隔が 252〜352ms、`END` より後に届いたフレームが 0 枚であること（2026-11-22）
- `jpeg` の再送を寿命 500ms にし、`END` にフレーム ID の範囲を、無応答の閾値を 20 秒にした版で、`--silence --ping-every 6` の検証項目がすべて通ること（2026-11-22）
- dummynet で ESP からの UDP に損失を入れ、10 回のバースト（50 枚）で届いた枚数を比べた（2026-11-22）

  | `jpeg` の再送 | 損失 2% | 損失 5% |
  |---|---|---|
  | なし（`LIFETIME_MS=0`） | 23 | 13 |
  | 寿命 500ms | 27、44、50、50、49 | 44、42、42、45 |

  寿命 500ms で届かなかった分の多くは、ESP が送信期限の 250ms を超えて捨てた枚である（たとえば 45 枚送って 45 枚届いた）。到着間隔は 0〜900ms にばらつく。受信側が aiortc なので、ブラウザでの値は別に確かめる
- 寿命 500ms で 20 回のバーストを損失なしで送ったときの内部 RAM の空きの最小値は約 45KB、損失 2% と 5% を 4 回続けたときは約 40KB
- ローカルシグナリングのビルドはクラウドシグナリングを動かさないので、`event_access` を更新しない。grant の期限までに通常のビルドへ戻す

## 確かめていないこと

- このファームウェアの通常のビルド（クラウドシグナリング）での観測ページとの接続。契約に合わせた観測ページがまだない

- 802.1X/EAP のアクセスポイントへの接続（設定項目とビルドは `esp_webcam` と同じ）
- バッテリー駆動時の消費電力と発熱

## 既知の問題

開発用ビルド（HTTP を許可）から通常のビルドへ書き換えると、保存済みの `http://` のシグナリング URL が不正とみなされ、同じ設定に入っている Wi-Fi の SSID とパスワードも読み込まれない。書き換えたら設定し直す。

通信が止まっている間にトークンの更新が始まり、そのまま再起動すると、起動時に `refresh was interrupted; reapproval required` となって再承認が要る。

ICE が成立しないセッションの peer を開いたままにすると、Wi-Fi の接続を保ったまま、ゲートウェイにも Mac にも届かなくなることがあった（3 回。いずれも peer を開いてから 30〜40 秒後）。
peer が STUN を送り続けたためとみているが、原因は確かめていない。
`main/burst_sender.c` も、`esp_webcam/main/main.c` と同じく、offer から 30 秒たっても DataChannel が開いていない peer を閉じる。
開発用ビルドとローカル環境で、ICE が成立しないセッションが 4 回続いても通信が止まらないことを確かめた。
30 秒で閉じることの余裕と、通常のビルドで ICE が成立しない場合は確かめていない。

寿命 500ms・損失 2% の 1 回（上の表の 27 枚）で、後半の 4 回のバーストがほぼ届かず、その起動での内部 RAM の空きの最小値が約 8KB だった。この回はシリアルのログを取っておらず、原因は確かめていない。同じ条件をログを取りながら 4 回繰り返したときは再現せず、最小値は約 40KB だった。

内部 RAM は、Wi-Fi・lwIP・mbedTLS のバッファを PSRAM に置く設定（`sdkconfig.defaults`）で、接続中の空きの最小値が約 15KB から約 40KB に増えた。この設定だけでは通信断は止まらなかった。
