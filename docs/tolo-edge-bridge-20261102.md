# ESP32-S3 を tolo-edge-bridge / tolo-web につなぐ

> 現行のシグナリング・認可仕様。ビルド・書き込み・設定の入口は
> [`../esp_webcam/README.md`](../esp_webcam/README.md)。
> 2026-11-02 作成、2026-11-16 更新。

## 構成

```text
[管理UI (console)] --WebRTC/Firestore 既存--> [観測ページ (edge)] --WebRTC/Firestore 新規--> [ESP32-S3 (edge)]
                                                     |  JPEG DataChannel (JPG1)
                                                     +--> canvas -> 人検出 -> 管理UIへ再配信
```

- 管理UI ↔ 観測ページのシグナリングは既存のまま（onSnapshot）
- ESP ↔ 観測ページのシグナリングは Firestore REST のポーリング
- ESP は映像だけを送る。検出は観測ページのブラウザで行う
- `viewer-server/` は使わない

## 認証とトークン

1. 管理UIで ESP カメラを登録し、Web Serial で `edge_device_id` と `idp_url` を書き込む
2. ESP は `{idp_url}/oauth2/device_authorization` を呼ぶ
   - `client_id`: `esp-camera`
   - `scope`: `events.stream`
   - `event_id` と `edge_device_id` は送らない
3. IdP は `device_code` と `user_code` を返す。ESP は `user_code` を次の JSON Lines で出力する

   ```json
   {"type":"device_authorization","user_code":"ABCD-EFGH","verification_uri":"https://auth.example/device","expires_in":600}
   ```

4. スタッフが管理UIで `user_code` を承認する。管理UI/BFF が、選択したカメラの
   `event_id` と `edge_device_id` を IdP の `POST /api/device-authorization/approve` へ送る
5. ESP は `{idp_url}/oauth2/token` を polling し、承認後に `event_access` と Refresh Token を受け取る
   - `grant_type=urn:ietf:params:oauth:grant-type:device_code`
   - `event_access` のクレーム: `scope=events.stream`、`token_use=event_access`、
     `tenant_id`、`event_id`、`edge_device_id`、有効期間10分
6. ESP は `IssueFirestoreToken` を呼ぶ
   - `POST {signaling}/tolo.edgebridge.v1.SignalingService/IssueFirestoreToken`
   - `Authorization: Bearer <event_access>`
   - `Content-Type: application/json`
   - `Connect-Protocol-Version: 1`
   - body `{}`（Edge Bridge は event_access の `edge_device_id` を使う）
7. 返った `firebaseCustomToken` で Firebase Auth にサインインする
   - エミュレータ: `http://<auth-host>/identitytoolkit.googleapis.com/v1/accounts:signInWithCustomToken?key=<apiKey>`
   - 本番: `https://identitytoolkit.googleapis.com/v1/accounts:signInWithCustomToken?key=<apiKey>`
8. 以後の Firestore REST は `Authorization: Bearer <idToken>`

event_access は応答の `expires_in` の70〜80%で更新する。更新は一度に1つだけ行い、
送信前に `refresh_in_progress` を NVS に記録する。新しい Refresh Token を保存してから
旧トークンを破棄し、`invalid_grant` なら再承認が必要な状態にする。更新中に再起動した場合も
再承認が必要になる。ネットワーク障害はバックオフして再試行する。
Firebase の ID トークンは、event_access が変わっていない間だけ `securetoken` で更新する。
event_access を更新したときは、新しい event_access で `IssueFirestoreToken` を呼び直し、
`signInWithCustomToken` でサインインし直す。`securetoken` の更新だけではカスタムクレームの
`expires_at` が古いまま残り、古い期限を過ぎると Firestore のルールで拒否されるためだ。
Firestore が 401/403 を返したときも、現在の event_access でカスタムトークンを取り直して
サインインし直し、同じ要求を1回だけ再試行する。必要なら event_access の Refresh も行う。
Refresh Token の期限は24時間で、承認から7日を超えない。7日を過ぎたら再承認する。

トークンと Refresh Token は `cloud` 名前空間に保存し、UART・HTTPログ・`show` には出さない。
`show` で確認できるのは種別と有効期限、認可状態だけとする。NVS は既定で
XTS-AES 暗号化される（[`nvs-encryption.md`](nvs-encryption.md)）。

### 認可失敗時の扱い

- 資格情報を送る経路は HTTPS を必須にする。`CONFIG_WEBCAM_ALLOW_INSECURE_HTTP` の
  既定は `n` で、HTTP へ自動リダイレクトしない。HTTP はローカル開発時だけ明示する。
- `invalid_grant`、grant 期限切れ、再承認が必要な状態では送信を止め、peer を切断し、
  送信途中の JPEG・offer・answer を破棄する。認可タスクから peer API は呼ばない。
- 再承認後は Firebase セッションと SDP を引き継がず、新しい接続を待つ。
- Web Serial の `device_authorization` は長さ 1 のキューへ要求を入れ、HTTP/TLS・
  認可処理・`user_code` の出力は cloud タスクで行う。キュー満杯または cloud
  ワーカー未起動なら `authorization_queue_full_or_unavailable` を返す。
- 認可開始の大きな作業領域はヒープへ置く。トークン本文はログに出さない。

## Firestore の契約

パス:

```text
tenants/{tenantId}/events/{eventId}/edgeDevices/{edgeDeviceId}/sessions/{sessionId}/signals/{signalId}
```

- セッションは観測ページ（console）が BFF 経由の `RequestConnection` で作る
- ESP は `sessions` を `?pageSize=40` で読み、`status == "requested"` を探す
  - 応答に `nextPageToken` がある場合は URL エンコードして
    `?pageSize=40&pageToken=...` で最大 5 ページ（最大 200 文書）まで辿り、
    その範囲で見つかった有効な新鮮な `requested` セッションの中から
    パース済みの最新 `createdAt` を選ぶ。ページの途中では打ち切らず、
    5 ページに達するか `nextPageToken` が無くなるか、直前と同じページトークンが
    返ったときに止める。古い文書が 10 件以上残っていても新しいセッションを
    見落としにくくしつつ、応答は 1 ページずつ 32 KiB バッファに収め、
    ページ数・メモリも有界にする
  - `createdAt`（Firestore の RFC3339 UTC タイムスタンプ）が現在より5分（300秒）を
    超えて古いセッションは、閉じた観測ページの残骸とみなして無視する。
    小数秒も含めて比較し、ちょうど300秒（例: `300.000000000` 秒）は有効、
    300秒を1ナノ秒でも超えたら無視する
  - 端末の時計が SNTP で未同期の間に古いセッションを拾わないよう、`createdAt` が
    端末の現在時刻より60秒を超えて未来のセッションも無視する。
    ちょうど60秒は有効、60秒を1ナノ秒でも超えたら無視する
  - この未来スキュー判定が有効なのは、起動直後で時計が epoch 0 付近など実時刻より
    大きく遅れている間（実セッションが未来 +60 秒超に見えて拒否される）に限る。
    端末時計が数分遅れているだけなら、実際には5分を超える古いセッションでも
    端末からは新鮮に見えて採用され得る。また60秒を超えて遅れた時計では、
    新しいセッションも未来 +60 秒超として拒否され続けるため SNTP 同期
    （または `clock` による手動設定）が必要
  - `createdAt` は小数秒をナノ秒精度で解釈する（Firestore の 0/3/6/9 桁に加え、
    1〜9 桁はゼロ埋めして解釈し、10 桁以上は不正として扱う）
  - `createdAt` が解釈できないセッションは新しいセッションとして採用しない
  - 処理済みの最新 `createdAt` 以前のセッションは、パース済み時刻の比較で従来どおり無視する
  - 新しさの選択は、最大 5 ページの走査範囲で見つかった有効な新鮮なセッションの中から
    パース済みの最新 `createdAt` を選ぶ
    （小数桁が混在する文字列の辞書順には依存しない）
  - いったん target を保持しても、offer を送る前でまだ接続が確立していない間は
    2 秒ごとに `sessions` を読み直し、現在の target より新しい新鮮なセッションが
    あればそちらへ切り替える（観測ページの再読み込み・再オープンで、5 分以内の
    旧セッションが残ったままでも新しいページを待たせない）。offer 送信後・
    接続中は既存 peer を守るため切り替えない。切り替え時は offer/answer 状態と
    待機中の SDP を破棄し、旧 target の `createdAt` を処理済みとして記録する
- ESP は `signals` を `?pageSize=20` で読み、`from == "console"` の description/offer を探す
- ESP は answer を `from: "edge"` で書く
  - `createdAt` は `batchWrite` の `updateTransforms` で `REQUEST_TIME` を設定する
  - ルールが `createdAt == request.time` を要求するため
- ESP は `sessions` 読み取り・`signals` 読み取り・answer 書き込みで 401/403 を受けた場合、
  トークンを再発行して同じ操作を 1 回だけ再試行する（期限切れトークンの通常復旧）
  - 再試行後も 401/403 のときは、対象セッションが削除済み・権限なしとみなし、
    `signals` や answer を叩き続けない。対象セッションを破棄して
    offer/answer 状態と待機中の answer SDP をクリアし、その `createdAt` を
    処理済みとして記録したうえで、次ループで `sessions` を即再取得し、
    より新しい新鮮なセッションがあれば切り替える
  - 同じ認証失敗ウィンドウでのトークン再発行は 5 秒間抑止し、300ms ごとの
    `signals` ポーリングや 100ms ごとの answer 書き込みで再発行を連打しない
- 観測ページは `from: "console"` で offer を書く（既存の `serverTimestamp()`）
- ICE は non-trickle。観測ページは gathering complete まで待って offer を 1 回だけ書く
- ESP は answer に自分の候補を含める。`jpeg` DataChannel は接続後に ESP が作る

ESP が書く answer の形:

```json
{
  "writes": [{
    "update": {
      "name": "projects/<project>/databases/(default)/documents/tenants/.../signals/<id>",
      "fields": {
        "from": { "stringValue": "edge" },
        "payload": { "mapValue": { "fields": {
          "kind": { "stringValue": "description" },
          "description": { "mapValue": { "fields": {
            "type": { "stringValue": "answer" },
            "sdp": { "stringValue": "v=0..." }
          }}}
        }}}
      }
    },
    "currentDocument": { "exists": false },
    "updateTransforms": [
      { "fieldPath": "createdAt", "setToServerValue": "REQUEST_TIME" }
    ]
  }]
}
```

## ネットワーク

ESP とホスト PC は同一 LAN に置き、ESP から到達できるホストの LAN IP を使う。Firestore / Auth を HTTPS にする場合も、開発環境をインターネットへ公開するトンネルは使わない。必要なら LAN 内に HTTPS のリバースプロキシを用意する。

## ESP の設定

UART0（115200bps、GPIO43=TX / GPIO44=RX）で設定する。

```text
signaling   Edge Bridge の base URL（例: http://192.168.1.20:8787）
cloud       Edge device ID（16 桁小文字 hex）
            IdP issuer（http(s)://host[:port]、パス・末尾スラッシュなし）
            Firebase project ID / Web API key
            Firestore emulator host:port（本番は空）
            Auth emulator host:port（本番は空）
show        active/saved の設定と認可状態
reboot      反映
```

通常はこの対話操作ではなく、管理UIの Web Serial から JSON Lines を書き込む。
JSON Lines は `config` / `status` / `device_authorization` / `reboot` に対応し、
設定成功時は `{"type":"config_result","ok":true}` の約500ms後に再起動する。
Wi-Fi パスワードとトークンは JSON にもログにも出さない。

- EAP の証明書を保存している場合、`cloud` の blob と合わせて NVS の空きを確認する。
  足りない場合は不要な資材を消去する
- `cloud` の v1 blob は v2 へ移行する。未知の版・サイズは再解釈せず、ビルド既定値へ戻す
- エミュレータを使う場合、Firestore / Auth のホストは ESP から到達できる PC の LAN IP
  （例: `192.168.1.20:8080`）か、LAN 内の HTTPS リバースプロキシの URL を指定する。
  `127.0.0.1` は ESP 自身を指すため使えない。
  API key はエミュレータなら任意の非空文字列（例: `demo-key`）でよい
- 時刻は SNTP（`pool.ntp.org`）で合わせる。オフラインでは `clock` で手動設定する
- `tenant_id` / `event_id` / `edge_device_id` は event_access のクレームから ESP が読む
- `signaling` の URL は既存の `network` 設定を再利用する

## 観測ページ

`.../observation/<観測ページのedgeDeviceId>?camera=<ESPのedgeDeviceId>` を開く。

- `camera` があると ESP を既定の映像ソースにする
- 観測ページは ESP セッションの console 用 Firestore トークンを BFF から取得する
- 管理UIから観測ページの edgeDeviceId に接続すると、検出オーバーレイ付きで映像が届く
- ESP は Observation に登録しない。Heartbeat も持たない

## 既知の制約

- 観測ページに console 相当の Firestore 書き込み権限が渡る（同一イベント内の
  セッション削除が可能）。PoC の割り切り。将来は edge-bridge にカメラ専用ロールを
  追加するか、BFF でセッション ID を限定する
- Firestore/Auth への HTTPS ポーリングは TLS ハンドシェイクの負荷が大きい。
  接続中は signals のポーリングを止め、sessions の間隔を空ける
- 同時接続は 1 台。ESP は 1 つの peer しか持たない
- 再接続は観測ページの「停止 → 開始」で新しいセッションを作る
- 実機での確認は別 PC の ESP-IDF 環境で行う

## 確認手順

1. tolo-web の compose で firebase-emulator / IdP / edge-bridge / web を起動
2. 管理UIで ESP カメラを登録し、Web Serial で Wi-Fi・signaling・IdP・Firebase・
   `edge_device_id` を書き込む
3. ESP が出力した `user_code` を使って管理UIで承認する
4. 観測ページを `?camera=` 付きで開いて開始
5. 管理UIから観測ページの edgeDeviceId に接続
6. ESP の `/rtc-status` で `channel_open`、`sent_frames`、`acked_frames` を確認
7. `/status` で `valid_jpegs` と `transfer_errors` を確認
8. `show` で `Authorization: approved` と event_access / Refresh Token の有無を確認

## シリアルポートからの書き込み

通常の USB-UART / USB Serial/JTAG ポートから書き込む場合は `tools/flash_serial.py` を使う。
`PORT` は環境に合わせたポート名に置き換える。
`build/flasher_args.json` があればオフセットと flash 設定をそこから読む。

```sh
cd esp_webcam
# ESP-IDF の Python 環境で
python tools/flash_serial.py --port PORT --check   # 接続確認
python tools/flash_serial.py --port PORT           # 書き込み
python tools/flash_serial.py --port PORT --erase   # 全消去してから書き込み
python tools/flash_serial.py --port PORT --build-dir build-fast
```

`--after no_reset` などが必要なボードでは指定する。2026-12-18 改訂の新基板は
J2 の USB-C → CH340G → UART0 で、`flash_serial.py` の既定の DTR/RTS 自動リセットと
`--after hard_reset` が使える（タクトボタンはなく、TP4(/EN)・TP5(/GPIO0) のテストパッドで手動操作）。
Pico debugprobe の UART 経由は
`tools/flash_debugprobe.py` を使う（no-reset と CDC のタイムアウト制御が必要なため）。
新基板で debugprobe を使う場合は CH340G の UART と並列にならないよう切り離す。

`flash_serial.py` が使えない場合は、ビルドディレクトリで esptool を直接使う。

```sh
cd esp_webcam/build
uvx --from esptool esptool --chip esp32s3 --port PORT \
  --baud 115200 --before no-reset --after no-reset write-flash @flash_args
uvx --from esptool esptool --chip esp32s3 --port PORT \
  --baud 115200 --before no-reset --after no-reset verify-flash @flash_args
```

書き込み後は bootloader に留まる。IO0 の GND 接続を外し、EN をリセットするか
再給電して通常起動する。

## ビルド（ESP-IDF v6.1）

`esp_webcam/` で次を実行する。

```sh
git submodule update --init --recursive
idf.py set-target esp32s3
idf.py reconfigure   # Kconfig の項目を追加・変更したとき
idf.py build
```

`idf.py reconfigure` を省くと、既存の `sdkconfig` に新しい `CONFIG_WEBCAM_*` が
入らずコンパイルに失敗する。設定を Kconfig で与える場合は `idf.py menuconfig` の
`ESP webcam` で Edge Bridge URL・edgeDeviceId・Firebase project/API key・
emulator ホストを入力する。シリアルで設定する場合は空のままでよい。

ビルド後は UART 経由で書き込む。Pico debugprobe の配線と IO0/EN の操作は
[`../esp_webcam/README.md`](../esp_webcam/README.md) を参照する。書き込み後、
Web Serial またはシリアルで Wi-Fi・signaling・IdP・Firebase・`edge_device_id` を
設定し、`reboot` する。
