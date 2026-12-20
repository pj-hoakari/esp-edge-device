# stamps3_camera

M5StampS3 Bat（M5STACK-S015）に Stamp-AddOn Cam3660（M5STACK-A182、OV3660）を付けた構成で、観測ページの依頼を受けたときだけ 1280×720 の JPEG をバーストで送るファームウェア。
JPEG は `esp_webcam` と同じ `jpeg` DataChannel（JPG1 形式）で送るが、常時は送らない。

認可、Edge Bridge 経由の Firestore シグナリング、シリアルでのネットワーク・クラウド設定、802.1X/EAP は `../components/esp_webcam_common/` の共通コンポーネントを使う。
送信は `esp_webcam/main/main.c` を使わず、StampS3 固有の `main/burst_sender.c` が受け持つ。

| ファイル | 役割 |
|---|---|
| `main/stamps3_main.c` | 起動順序（NVS、シリアル設定、カメラ、Wi-Fi、WebRTC） |
| `main/camera_ov3660.c` | esp32-camera で OV3660 から 720p の JPEG を取り込み、寸法と構造を検証して最新の 1 枚を `camera_read_frame` に渡す |
| `main/burst_sender.c` | WebRTC の peer を持ち、依頼に応じてバーストを送る。撮影は専用のタスクが撮影時刻ごとに PSRAM のキューへ入れ、peer のタスクがキューから順に送る |
| `main/burst.c` | 依頼の解析とバーストの撮影時刻の管理（ホストテストあり） |
| `main/local_signaling.c` | 開発用。LAN の HTTP で SDP offer を受ける |
| `tools/burst_console.py` | 開発用。観測ページの代わりにバーストを依頼して検証する |

## バースト観測の DataChannel 契約

観測ページが作る `control`（reliable、ordered）と、ESP が作る `jpeg`（unordered、reliable）の 2 本を使う。
依頼と完了通知は取りこぼすと先に進めないので `control` に載せ、フレームは従来どおり `jpeg` に載せる。

| 向き | チャネル | メッセージ | 意味 |
|---|---|---|---|
| ページ → ESP | `control` | `BURST:<id>:<枚数>:<間隔ms>` | バーストの依頼。枚数 1〜50、間隔 100〜2000ms。バースト中の依頼は無視する |
| ページ → ESP | `control` | `PING` | 生存通知。3 秒ごとに、バーストを回すスケジューラとは別のタイマーで送る |
| ESP → ページ | `jpeg` | JPG1 の断片 | 撮影は 1 枚目が依頼の直後、以降は依頼時刻から `間隔ms` ごと。送信は撮影を待たず、撮った順に続けて送る。JPG1 の時刻欄（ミリ秒）は撮影時刻で、送信時刻ではない。フレーム ID はバーストをまたいで増え続ける |
| ページ → ESP | `jpeg` | `ACK:<フレーム ID>` | 従来どおり。組み立てたフレームごとに返す |
| ESP → ページ | `control` | `END:<id>:<送った枚数>:<最初のフレーム ID>:<最後のフレーム ID>` | バーストの完了。最後のフレームを送り終えてから送る。送った枚数が 0 のときフレーム ID は 0 |

- ESP は、ページからのメッセージ（`PING`、`BURST`、`ACK`）が 20 秒途絶えると peer を閉じる。不意に消えたページの後、次のページが接続できるまで最長でこの時間かかる（cloud_signaling は peer が生きている間は新しいセッションを探さない）。
- 撮影の時刻に新しいフレームが取れないときは、次に取れたフレームでその枠を埋める。その分だけ間隔が伸びるが、枚数は減らない。PSRAM を確保できない枚は送らず、`END` の枚数が減る。送り始めた枚は期限で捨てず、送り終えるまで待つ。esp_peer の送信キャッシュ（64KB）が埋まって `ESP_PEER_ERR_NO_MEM` が返る間も、捨てずに待つ。送信中の枚が 20 秒進まないときは peer を閉じる。
- 撮影時刻はセンサーが取り込んだ時刻なので、依頼の間隔からセンサーの 1 フレーム分（約 17fps で約 58ms）までずれる。ページは間隔ではなく JPG1 の時刻を使う。
- `jpeg` は届くまで再送する（`CONFIG_STAMPS3_JPEG_RELIABLE`、既定で有効）。届いた枚数と `END` の枚数の差が取りこぼしである。
- `jpeg` を寿命 500ms の部分再送にすると、損失があるときに `jpeg` が流れなくなった。ESP のログでは、esp_peer の FORWARD-TSN が数分に 1 回しか出ていない。受信側（aiortc）では、欠けた断片を含むメッセージが FORWARD-TSN まで再組み立てキューに残って受信ウィンドウを埋める。FORWARD-TSN の後は溜まった分が一度に届き、ESP は大量の ACK を受けて内部 RAM の空きが約 3KB まで落ちた。Chrome でも同じ仕組みで詰まると見ているが、確かめていない。再送なしも捨てた断片が残る点は同じで、短い試験ではまとめて届く様子があった。esp_peer はバイナリ配布で直せないので、部分再送は比較のためだけに残す。
- 識別子 `<id>` はページが決める。ESP は `END` で返すだけで、重複の検査はしない。
- `jpeg` が開く前やバースト中の依頼には何も返さない。ページは `END` を待つ時間に上限を設ける。
- `END` と最後のフレームは別のチャネルなので、到着順は保証されない。ページはフレーム ID が `END` の範囲に入るかでバーストへの帰属を決め、`END` の後に範囲内のフレームが届いても受け取る。損失 5% では、`END` から 0.5 秒以上遅れて届く枚があった。
- センサーはバーストの間も止めず、約 17fps で取り込み続ける。送るのは依頼された枚だけである。

tolo-web の観測ページ（v0.16.0 以降）はこの契約で依頼する。
20 枚・200ms の `BURST` を送り、`END` を受けたらすぐ次を依頼する。`PING` は 3 秒ごとに送り、組み立てたフレームごとに `ACK` を返す。

`esp_webcam` の HTTP 診断（`/status`、`/rtc-status`、`/stream` など）は載せていない。
状態は `logs on` で出るログで見る（`camera: captured ... fps` と `burst: burst ... done`）。

## 対象と前提

- ボード: M5StampS3 Bat（ESP32-S3-PICO-1、Flash 8MB、PSRAM 8MB Octal）
- PSRAM は 40MHz で使う（`sdkconfig.defaults`）。80MHz では Wi-Fi の送信中に読み書きが化ける（「既知の問題」を参照）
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

電源と PSRAM を調べるときは、`CONFIG_STAMPS3_DIAG_POWER=y` を足してビルドする（開発専用）。
PSRAM の 2MB の領域にパターンを書いては読み直し、合わなかった語を `diag: psram ... error` で出す。
あわせてブラウンアウト検出器の閾値を 2.44V から 3.19V まで 0.6 秒ごとに切り替え、3.3V がその閾値を下回った 100ms の区間を数える。
集計は 10 秒ごとの `diag: power [...]` に出る。このビルドはブラウンアウトで再起動しない。閾値の電圧は ESP-IDF の Kconfig にある概算値である。
`CONFIG_STAMPS3_DIAG_TX_LOAD=y` も足すと、アクセスポイントなしで Wi-Fi 停止、1Mbps の生フレーム送信、MCS7 の生フレーム送信を 20 秒ずつ繰り返し、区間ごとに集計する。

## tolo-web なしでの検証

`sdkconfig.local.defaults` で `CONFIG_STAMPS3_LOCAL_SIGNALING` を有効にしたビルドは、クラウドシグナリングを止め、80 番の `POST /offer` で SDP offer を受けて answer を返す。
同じサーバーの `GET /diag` は、シリアルの `diag: boot` 行と同じ内容（起動回数、直前のリセット理由、電源投入からのリセットの累計、稼働時間、内部 RAM の空き、ELF の SHA256 の先頭）をテキストで返す。USB を PC につながずに給電だけで試験するとき、リセットの回数をネットワークから読むために使う。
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
- 依頼ごとに指定の枚数が届き、JPG1 の時刻の間隔の中央値が指定の ±50ms に入る
- 依頼の間の待機中（既定 15 秒）にフレームが届かず、待機の後のバーストも届く
- 届いたフレームの ID が `END` の範囲に入る
- バースト中の別の依頼は無視される
- `--silence` のとき、`PING` を 23 秒（`--silence-wait`）止めると ESP が peer を閉じ、新しい offer で再びバーストできる

ESP の IPv4 はシリアルの `show` で確かめる。
枚数・間隔・回数・待機時間・`PING` の間隔は `--count`、`--interval`、`--bursts`、`--idle`、`--ping-every` で変える。
最後に、依頼・送信・受信の枚数の合計を出す。

バーストごとに、JPG1 の時刻の間隔と指定の差（p90 と最大）、`END` が届いた時刻と最後の撮影時刻の差を出す。後者は Mac の時刻で測るので、ESP のログ（`burst ... done`）より約 1 秒長く出る。
`jpeg` は unordered なので、フレームは ID の順に届くとは限らない。ハーネスは ID の順に並べ直して数える。

取りこぼしは `--loss <割合>` で調べる。チャネルが開いた後に受け取ったデータグラムを、ハーネス側でこの割合だけ捨てる。ESP から Mac への向きの損失だけを模す。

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

次の 6 項目は、撮影のたびに送る方式（feb93f1 まで）での結果である。

- ローカルシグナリングのビルドと `burst_console.py --silence --idle 12` で、上の検証項目がすべて通ること（2026-11-22）。5 枚・300ms の依頼に 4 回とも 5 枚が届き、ESP の送信時刻の間隔の中央値は 299〜300ms、1 枚約 26KB。待機中の送信は 0 枚で、内部 RAM の空きの最小値は約 65KB
- 同じ構成で `--bursts 8 --idle 2` とし、Mac での到着間隔が 252〜352ms、`END` より後に届いたフレームが 0 枚であること（2026-11-22）
- `jpeg` の再送方式を `--loss` と dummynet の損失で比べた（2026-11-22）。寿命 500ms の部分再送は、損失 2% で 37 回目のバーストから 0 枚になり（`--loss`、60 回で 300 枚中 183 枚）、dummynet での 15 分の連続試験では 1250 枚中 4 枚しか届かなかった。reliable は損失 2% で 300 枚中 298 枚が届き、届かなかった 2 枚は ESP が送信期限で捨てた枚だった
- reliable の上で送信期限を比べた（損失 5%、30 回、150 枚、2026-11-22）

  | 送信期限 | 送信 | 受信 | ESP が捨てた枚 | 送信時間の最大 | 内部 RAM の最小 | 到着間隔 p90 |
  |---|---|---|---|---|---|---|
  | 250ms | 139 | 138 | 10 | 253ms | 約 29KB | 587ms |
  | 600ms | 150 | 149 | 0 | 350ms | 約 40KB | 543ms |

  250ms では途中まで送った枚を捨て、その分の送信が無駄になっていた
- 最終の設定（reliable、送信期限 600ms、無応答 20 秒）で、`--silence --ping-every 6` の検証項目がすべて通り、損失 2% の 30 回で 150 枚がすべて届いた。内部 RAM の空きの最小値は約 40KB（2026-11-22）
- 最終の設定で、`--loss` の損失 2% と 5% を 15 分ずつ連続で回した（各 250 回、1250 枚、2026-11-22）。2% は 1250 枚すべてが期間内に届いた。5% は 1250 枚すべてが届き、そのうち 2 枚は `END` から 0.5 秒以上遅れて次の待機中に届いた。ESP が捨てた枚は 0、送信時間は中央値 189ms・最大 522ms、内部 RAM の空きの最小値は約 40KB で変わらず、再起動とブラウンアウトはなかった
- キューの方式では、受信側の取りこぼしを、送信期限が 600ms、送信キャッシュが 64KB の設定で測った。送信キャッシュの大きさのほかは上の 6 項目と同じ設定である
- 撮影を PSRAM のキューに溜め、送信と並行させる方式を、撮影のたびに送る方式（`feat/stamps3-burst-on-request` の feb93f1）と比べた（2026-11-22、ローカルシグナリングのビルド、待機 2 秒）

  | 条件（受信枚数 / 依頼枚数） | 撮影のたびに送る | キューに溜めて並行して送る |
  |---|---|---|
  | 5 枚・300ms、損失なし、3 回 | 15/15 | 15/15 |
  | 10 枚・100ms、損失なし、5 回 | 27/50（ESP の報告で送信 31 枚。`END` が Mac の時刻で最大約 9.6 秒遅れたが、ESP のログを取っておらず理由は確かめていない） | 41/50（1 回止まった。既知の問題を参照）。再試験の 10 回では 100/100 |
  | 10 枚・300ms、損失 5%、10 回 | 92/100 | 100/100 |
  | 50 枚・200ms、損失なし / 2% / 5%、各 5 回 | 依頼できない（上限 10 枚） | 250/250、250/250、248/250 |

  - 50 枚・200ms で、キューの最大は 2〜6 枚、PSRAM の空きの最小値は約 6.8MB。送信時間の最大は損失なしで約 110ms、損失 5% で約 570ms
  - 損失 5% の 2 枚の欠けでは、JPG1 の時刻の間隔が約 400ms 空いた。この回は ESP のログが止まっていて、撮影されなかった枠か送信期限で捨てた枚かは分けられていない。同じ設定の別の 5 回（250 枚）では、すべて届き、捨てた枚も 0 だった
  - JPG1 の時刻の間隔と指定の差は、p90 で約 30〜45ms、最大で約 90ms
  - 撮影を peer のタスクで行う版では、損失 5% で peer のタスクが止まる間に撮影時刻が飛び、250 枚中 15 枚が欠けた（送信期限で捨てたのは 3 枚）。撮影を専用のタスク（コア 0）に分けて解消した
  - 送信キャッシュが 128KB のままでは、50 枚のバーストを続けると接続中の内部 RAM の空きが下がり続け、約 9KB（`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` を 4096 にした試験では 68 バイト）まで落ちた。peer を閉じると戻る。64KB にすると、損失なしで約 72KB、損失 5% で約 28KB の空きで止まった
  - 送信キャッシュを 64KB にすると、損失 5% で `esp_peer_send_data` が `ESP_PEER_ERR_NO_MEM`（-2）を返した。このとき内部 RAM の空きは約 29KB あり、キャッシュの上限とみて待つようにした。`END` の送信でも同じ値が返ったので同じく待つ
- 受信側はすべて aiortc である。Chrome（usrsctp）での再送の挙動と値は確かめていない
- ローカルシグナリングのビルドはクラウドシグナリングを動かさないので、`event_access` を更新しない。grant の期限までに通常のビルドへ戻す

## 確認したこと（2026-12-20）

ブラウンアウト対策のコンデンサを追加した個体に、ローカルシグナリングのビルド（main の f117106）を全消去してから書き込んで確かめた。
Mac から Wi-Fi（RSSI −56〜−64dBm、TX 20dBm）で接続し、被写体は無地の天井（1 枚約 25〜30KB）である。

- ホストテスト（`burst_test`）と Docker でのビルドが通り、起動、PSRAM（40MHz）、NVS の暗号化、カメラの約 16fps の取り込みを確かめた
- `burst_console.py` の 5 枚・300ms、`--silence` で検証項目がすべて通った。50 枚・200ms を 12 回（約 5 分）依頼し、600 枚すべてが届いた
- 約 1 時間の試験を通して、電源投入からのブラウンアウト、panic、ウォッチドッグによるリセットは 0 回だった（`GET /diag`）
- 撮影の間隔はセンサーの周期（約 57.5ms）の倍数に丸められる。200ms の依頼では 172ms と 230ms が交互になり（平均 200ms、まれに 116〜126ms）、300ms の依頼では 287ms と 345ms が交互になる。JPG1 の時刻はセンサーのフレームの時刻から ±3ms ほどに収まる
- `END` を受けてすぐ次を依頼すると（tolo-web の観測ページと同じ）、バーストの間の空きは中央値 176ms、最大 235ms で、取りこぼしはなかった。50 枚・200ms を続けて依頼したときの実効は 5.03fps である（172ms では 5.83fps、300ms では 3.37fps）
- 5 枚・200ms の依頼から `END` までは約 0.96 秒で、フレームは撮影中に送り終わる

依頼する間隔は 200ms にする。
tolo-walk-calibration-poc のシミュレーションで、上の実測の撮影時刻を使い、通常の観測と周回キャリブレーションの両方を確かめた（詳細は tolo-walk-calibration-poc の `docs/device-timing-check.md`）。
300ms では、速く歩く人を BYTETracker が追いきれず、キャリブレーションの最低限にも届かない。

## 確かめていないこと

- このファームウェアの通常のビルド（クラウドシグナリング）での、tolo-web の観測ページとの接続
- 人が写る場面での 1 枚の大きさ（2026-12-20 の試験は無地の天井で約 25〜30KB）
- キューにフレームが残ったまま peer を閉じたときの解放、長時間の連続試験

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

バーストの送信中に 3.3V が下がり、PSRAM を 80MHz で使うと読み書きが化けてヒープが壊れる（2026-11-23 に特定）。`sdkconfig.defaults` で PSRAM を 40MHz にしている。

- 壊れ方: `CORRUPT HEAP: multi_heap.c:123` の abort か、TLSF の assert（`insert_free_block`、`block_locate_free`、`remove_free_block`）で再起動する。PSRAM のヒープは管理情報（`heap_t` と TLSF の管理表）を PSRAM の先頭に置くので、その読み出しが化けると検査に掛かる。`CORRUPT HEAP` に出るアドレスは、解放しようとしたポインタである。
- 電圧: `CONFIG_STAMPS3_DIAG_POWER` のビルドで 50 枚・200ms のバーストを 15 分ずつ 4 回送ると、3.3V が 2.84V を下回った 100ms の区間が 3〜9%、2.67V を下回った区間が 0.4〜1.7% あった（ブラウンアウト検出器の閾値による概算）。Mac の USB-C 給電、バッテリーなし、TX 20dBm である。3.3V は降圧 DC-DC（JW5712）で作られ、出力のコンデンサは 10µF が数個である（[回路図](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1222/S015-SCH_Stamp-S3BAT.pdf)）。
- 80MHz と 40MHz の比較: 同じビルドを 15 分ずつ交互に 2 回ずつ回した。80MHz では PSRAM の検査に 6 件と 11 件の化けが掛かり（ほとんどが 1 ビット）、2 回ともヒープ破損で再起動した。40MHz では 2 回とも化けも再起動もなかった。40MHz の回の電圧の落ち込みは、80MHz の回と同じかそれより多かった。
- アクセスポイントなしの生フレーム送信（`CONFIG_STAMPS3_DIAG_TX_LOAD`）でも同じで、Wi-Fi を止めている間は化けが出ず、送信中だけ出た。80MHz のまま PSRAM の ECC（`CONFIG_SPIRAM_ECC_ENABLE`）を有効にしたビルドでも、2.5 分の 1 回で 4 件出た。ECC が有効だったことは、ビルドの設定でしか確かめていない。
- 40MHz、診断なしのビルド（ローカルシグナリング）で、10 枚・100ms、50 枚・200ms、50 枚・200ms の損失 5% を繰り返した。47 分の回は 4900 枚中 4805 枚が届き、ブラウンアウトの再起動が 1 回あった（その回で 93 枚欠けた）。60 分の回は 7200 枚中 7196 枚が届き、再起動はなかった。どちらもヒープ破損は起きず、カメラは約 17fps、内部 RAM の空きの最小値は約 19KB だった。この節の試験はどれも、`ESP_PEER_ERR_NO_MEM` の枚を捨て、未 ACK を 2 枚までに抑える未コミットの `main/burst_sender.c` で行った。コミット済みの送信処理では確かめていない。
- 40MHz は PSRAM が電圧の落ち込みに耐えるようにする対策で、落ち込み自体は残る。ブラウンアウト（2.44V 未満）は 40MHz でも起きる。電源側の対策のうち、コンデンサを追加した個体では約 1 時間の試験でブラウンアウトが起きなかった（2026-12-20、「確認したこと（2026-12-20）」を参照）。バッテリーの接続と別の USB 電源は確かめていない。

バーストを送っている最中に、ブラウンアウト検出による再起動が 3 回あった（2026-11-22）。2 回は撮影のたびに送る方式の損失 5% の試験、1 回はキューの方式の 50 枚・200ms の損失なしの試験である。Mac の USB-C から給電し、バッテリーは確かめていない。内部 RAM の空きは直前で約 18KB、約 42KB、約 26KB で、RAM の枯渇とは結び付かない。上の電圧の落ち込みが 2.44V を下回ったものとみている。常時送信していたときの 30 分の試験では起きていない。

キューの方式の 10 枚・100ms の試験で 1 回だけ、バーストの 1 枚目の後にフレームも `END` も届かず、次の依頼も無視された（2026-11-22）。同じ接続のまま止まり、新しい接続では戻った。直前のバーストは損失なしで送信時間の最大が 585ms、キューの最大が 7 枚と、ほかの回より大きかった。シリアルには `cam_hal: NO-SOI` が出て、コンソールのログ出力も自ら止まっていた。ブラウンアウトが起きた試験と似た状況だが、原因は確かめていない。同じ条件の 10 回では再現しなかった。

直前の `END` から次の依頼まで約 1.4 秒以上空くと、依頼から最初の 1 枚が届くまでが約 0.14 秒から約 1.1 秒に延びる（2026-12-20、さらに長く空けた回では 3.15 秒）。
ESP のログでは、依頼を受けてから `burst ... done` までは空きによらず約 0.95 秒なので、遅れは ESP が `BURST` を受け取る前に起きている。
同じ経路の ICMP の ping は 3 秒空けても 6〜8ms で返った。
原因が ESP の受信処理（esp_peer の SCTP など）か、Mac 側の aiortc かは切り分けていない。
`END` を受けてすぐ次を依頼する tolo-web の観測ページには影響しない。複数のカメラに順に依頼する場合は、2 台以上で 1 周の時間が 1.3〜1.5 倍に延びる見込みである。

内部 RAM は、Wi-Fi・lwIP・mbedTLS のバッファを PSRAM に置く設定（`sdkconfig.defaults`）で、接続中の空きの最小値が約 15KB から約 40KB に増えた。この設定だけでは通信断は止まらなかった。
