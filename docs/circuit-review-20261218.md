# 回路レビュー（2026-12-18 改訂）

電源・USB給電・保護・レギュレータ、USB-UART/ESP32統合、フットプリント/シンボル、
秋月BOM・要件網羅の4観点で独立レビューした結果と、その後の修正をまとめる。
**基板レイアウト（`board/esp_webcam.kicad_pcb`）は 49.6×31.5mm（コア 49.6×27.0mm + 右下取り付けタブ）・
両面実装 31 部品・M2取り付け穴2とテストパッド14（いずれも基板のみ）で全配線・GND ベタ、
U2 周囲に局部 +3.3V ベタ、DRC 0 件・未配線 0・回路図等価性 0
（2026-12-27、KiCad 10.0.8）。実機検証は未実施。**

確認方法:

- KiCad 10.0.8 で回路図 ERC、ネットリスト、シンボルライブラリを確認
- 秋月電子の商品ページ・データシートPDFと KiCad 標準フットプリントのパッド座標を照合
- 秋月 18 SKU（31 部品）の型番・メーカー・価格・包装数・リンク・在庫を 2026-12-18 に再確認し、
  2026-12-27 の最適化後に BOM CSV（18 SKU・数量合計 31）と位置 CSV（31 行）を再確認
- 変更後に回路図 ERC **Errors 0 / Warnings 0**、31 部品・ネットリスト一致を再確認

## 1. 修正済みの事項

| 項目 | 内容 |
| --- | --- |
| U2 入力容量 | C1 を 2.2µF（35V B 1608）から **22µF 25V X5R 2012**（秋月 108240）へ変更。TPS1117LV33S の VIN 直近 6.8µF 以上セラミック条件に対応。C1/C4/C5/C6 を同一部品に統一 |
| U1 デカップリング | **C11 100nF 1608** を +3.3V–GND に追加（U1 の 3V3 ピン近傍配置用） |
| GPIO0 プルアップ | **R7 10kΩ** を GPIO0–+3.3V に追加。ESP32-S3 の内部弱プルアップ依存をやめた |
| U1 フットプリント | 標準 `RF_Module:ESP32-S3-WROOM-1` を `esp_webcam:ESP32-S3-WROOM-1` としてプロジェクト管理し、サーマルビア12本のドリルを 0.20mm→**0.30mm** に修正（プロジェクト下限 0.3mm 対応） |
| J1 フットプリント | SMDオスプラグ用 `USB_A_CNCTech...` は使用不可だったため、`esp_webcam:USB_A_ChangEnn_USB-4AF-103BS-C` を作成（DS1095ベース、SH Y=2.60mm、信号穴 φ0.90mm、取付穴 φ2.30mm、間隔 13.14mm） |
| F1 フットプリント | 11A品用 `MF-RHT1100`（パッド間隔10.2mm）は誤り。`esp_webcam:Fuse_Bourns_MF-RX110_72` を作成（5.1mm間隔、ドリルφ1.1mm、本体幅10.84mm・厚み3.1mm） |
| F2 フットプリント | `MF-RHT050`（Yオフセット1.2mm、穴0.71mm）は不一致。`esp_webcam:Fuse_Bourns_MF-R050` を作成（5.1mmインライン、ドリルφ0.8mm、本体幅7.9mm・厚み3.1mm） |
| CH340G シンボル | ライブラリと埋め込みキャッシュの Datasheet を秋月 `ch340.pdf`、Description を現行内容に更新。ライブラリ内のシンボル名を `CH340G` に統一 |
| ドキュメント | AGENTS の AP7361C ピン配列の誤り、古い USB Serial/JTAG 前提の記述、電流予算・入力容量・放熱・フットプリント情報を更新 |
| U1 3V3 デカップリング（2026-12-27） | **C12 10µF 16V X5R 1608**（秋月 117202）を U1 3V3 直近の下面へ追加。C11 100nF と併用 |
| U2 周囲の放熱・出力（2026-12-27） | C1/C2/C4/C5 を U2 の VIN/OUT 直下へ再配置。U2 タブ周囲に局部 +3.3V ベタ（F.Cu 30.7mm² / B.Cu 16.7mm²）と放熱ビアを追加 |
| RTS# 放電ピーク（2026-12-27） | **R8 1kΩ** を Q1 コレクタ–EN 間に直列挿入し、C3 1µF 放電ピークを約 3.3mA（CH340G の 4mA sink 定格内）へ制限。Q1 コレクタのネットを `/Q1_COLL` に分離 |
| 水晶配線（2026-12-27） | Y1・C9・C10 を下面の U3 XI/XO（pin 7/8）直下へ移動。/XI 合計 23.1mm、/XO 21.7mm（テストパッド枝含む） |
| テストパッド（2026-12-27） | TP1〜TP14（1.0mm 露出 SMD、`TestPoint:TestPoint_Pad_D1.0mm`、基板のみ）を追加。上面 +5V/+3.3V/GND/EN/GPIO0/J2 VBUS、下面 CAM_VBUS/U0TXD/U0RXD/DTR/RTS/XI/XO/GND |
| 取り付け穴クリアランス（2026-12-27） | H1/H2 周囲に半径 2.0mm の銅箔禁止ルールエリア（F.Cu/B.Cu）を設定し、φ4.0mm の M2 頭/スタンドオフ直下を銅箔フリーにした |
| 製造条件（2026-12-27） | コア幅を 49.5→49.6mm にして USB_DM の右基板端クリアランスを 0.5mm 以上確保。J2 のシールドスロットパッドを 1.1×2.2 / 1.1×1.9mm に拡大（アニュラリング 0.25mm） |

検証済み標準フットプリント: Y1（3225 4パッド SMD 水晶）、U3（SOIC-16）、U2（SOT-223-3_TabPin2）、
Q1/Q2（SOT-23、1=B・2=E・3=C）、D1、R/C の 1608・2012・5mm disc。
J2 は GCT USB4105 をベースに GND ランドを短縮した専用 `esp_webcam:USB_C_5077CR-16_SMC2`。

## 2. 残るリスク・未確認事項

### High

- **F1/F2 の PTC 選定は実測未確認**
  - F1 `MF-RX110/72-0`: Ihold 1.10A@23°C だが 0.89A@40°C、0.79A@50°C、0.69A@60°C、
    0.44A@85°C。初期抵抗 0.15〜0.25Ω、トリップ後最大 0.38Ω。
  - F2 `MF-R050`: Ihold 0.50A@23°C だが 0.41A@40°C、0.36A@50°C、0.32A@60°C。
    初期抵抗 0.41〜0.77Ω、トリップ後最大 1.17Ω。0.5A で最大 0.385V 降下。
  - ESP32-S3 の Wi-Fi TX ピークは 355mA@3.3V。カメラ電流は未実測で、720p カメラが
    0.4〜0.5A の場合、高温時の F2 保持電流不足や F1 の余裕不足、カメラ VBUS の
    4.75V 未満への低下が起こり得る。カメラ電流・突入電流・周囲温度を含めて再選定する。
  - 根拠: https://www.bourns.com/docs/product-datasheets/mf-rx72.pdf ,
    https://www.bourns.com/docs/Product-Datasheets/mf-r.pdf
- **USB 入力の突入電流・プリエニュメレーション負荷**
  - VBUS に C5 22µF、C1 22µF、C2 0.1µF、F2 後段に C6 22µF、LDO 後段に C4 22µF。
    USB 2.0 上流デバイスの目安（VBUS 容量 10µF 以下・突入電荷 50µC 以下）を大きく超える。
  - F1 は低温で 0.15〜0.25Ω しかなく突入を制限しない。PC の USB ポート保護・VBUS 低下・
    再起動のリスク。給電元の能力と突入電流を実測し、必要なら容量見直し・ソフトスタート・
    電流制限スイッチを検討する。
- **TPS1117LV33S の放熱**
  - θJA=140°C/W（放熱なし・無風）、TA=25°C の許容損失 0.714W、TJ 上限 125°C。
    VIN=5V、VOUT=3.3V では 300mA で 0.51W（ΔTJ≈71°C）、400mA で 0.68W、500mA で 0.85W。
  - OUT タブは **GND ではなく +3.3V**。2026-12-27 にタブ周囲へ局部 +3.3V ベタ
    （F.Cu 30.7mm² / B.Cu 16.7mm²）と放熱ビアを追加したが、θJA の改善量は未測定。
    Wi-Fi 連続送信＋カメラ HD で温度と 3.3V リップルを実測する。タブを GND ベタへ落とさない。
  - ESP32-S3-WROOM-1-N16R8 の推奨周囲温度上限は 65°C（R8 系）。筐体内温度も確認する。

### Medium

- **CH340G の USB ディスクリプタと実負荷の不整合**
  - CH340G の既定 `PWR=0x31` は 98mA 相当。実際の基板は ESP32（0.5A 供給能力推奨、
    Wi-Fi ピーク 355mA@3.3V）＋カメラ＋LDO 損失を含み、5V 入力換算で 0.6〜0.8A 級になり得る。
  - データシートは DTR# に 4.7kΩ プルダウンを付けるとディスクリプタの供給電流を
    増やせる旨を記載しているが、**そのまま付けると RTS# が High のとき Q2 が ON して
    GPIO0 を Low に引く**ため既存の自動リセット回路と衝突する。単純追加は不可。
- **CH340G の RTS# 端子電流（R8 追加後も実測が必要）**
  - R8 1kΩ の直列挿入で C3 1µF の放電ピークは約 3.3mA に制限され、4mA sink 定格内に収まる。
    ただし RTS# 波形、リセット幅、Windows/macOS/Linux での自動リセット成功は実機で確認する。
- **Windows の `ClassicReset` タイミング**
  - Windows は DTR/RTS を1本ずつ更新するため、EN の上昇開始から GPIO0 Low までに
    0.75×VDD 到達時間（10〜14ms）を超える遅延があると通常ブートを選ぶ可能性がある。
    macOS/Linux（UnixTightReset）と Windows の両方で自動リセット成功率を確認する。
    C3 を 10µF などへ増やすとダウンロードモード突入を妨げるため安易に増やさない。
- **ボタンなし運用の復旧性・debugprobe 競合**
  - タクトボタンは置かず、上面 TP4(/EN)・TP5(/GPIO0) と下面 TP8(/U0TXD)・TP9(/U0RXD) の
    テストパッドで手動リセット・ダウンロードモード・UART 観測ができる。自動リセット失敗や
    CH340 故障時は TP4/TP5 を外部から操作して復旧する手順を実機確認する。
  - UART0 は CH340G と直結で、Pico debugprobe を並列接続するとバス競合する。
    debugprobe を使う手順は CH340G 側を切り離すか、モジュール端子へ直接接続する。
  - シリアルターミナル/ドライバが DTR/RTS を非対称のまま残すと、EN が Low 固定または
    GPIO0 が Low のまま次回起動でダウンロードモードになる。ハードウェアフロー制御を
    無効にする運用と、ポートを閉じてから電源再投入する手順を守る。
- **CH340G の未列挙時・電源投入時の挙動**
  - CH340G の POR 中（20〜50ms）は DTR#/RTS# が弱い high、USB 未列挙時は設定入力
    状態。EN/GPIO0 にグリッチが出ないこと、データなし USB 充電器給電で通常起動する
    こと、ホストのサスペンド/再オープンで誤ってリセット状態にならないことを実機確認する。
- **N16R8 と 8MB 設定の不一致**
  - `esp_webcam/sdkconfig.defaults` は `CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y` のまま。
    `esp_webcam/partitions.csv`、`esp_webcam/tools/flash_serial.py` のフォールバック、
    `docs/nvs-encryption.md` も 8MB 表記。8MB 設定でも先頭 8MB で起動は可能だが、
    16MB の半分が未使用。16MB 設定へ統一するか、8MB 運用を明記する。
- **USB-C データ線の ESD 保護なし**
  - J2 の D+/D− が CH340G へ直結されるようになった。ESD で CH340G が故障すると
    書き込み・設定・自動リセットがすべて失われる。低容量 ESD アレイ追加の余地を検討する。
- **カメラ VBUS の保護・逆流**
  - F2 は低速 PTC で、ホットプラグ時の突入や短絡では 2.5A で最大 4s トリップまで
    電源が垂下する。再起動許容要件の範囲だが、F2 が冷えるまでカメラ電源が戻らない。
  - J1 にセルフパワー機器を接続すると F2 を逆通しして +5V へ逆給電する経路がある。
    J1 と PC を A-A ケーブルで接続しない。逆流防止ダイオードや電流制限スイッチは
    今回の最小保護要件では省略している。
- **U2 の入力過電圧・逆電流**
  - TPS1117LVxx は VIN 推奨 2.5〜5.5V、絶対最大 6.5V、VOUT 絶対最大 VIN+0.3V。
    USB 5V±5% は範囲内だが余裕は小さく、ホットプラグのリンギングや非準拠電源で
    推奨外になる可能性がある。電源断・短絡時に C4 から逆電流が流れないか波形確認する。

### Low / Info

- LED D1 は Vf typ 1.8V、15mcd@5mA。R4 1kΩ では約 1.5mA で暗め（定格内）。
  視認性を上げるなら 330〜470Ω へ変更する。
- Q1/Q2 のベース電流は約 0.26mA、コレクタ定常電流は約 0.33mA で 2SC2712-GR の定格内
  （IC 150mA、PC 150mW）。VEBO 5V に対し逆バイアス 3.3V で問題ない。
- 水晶 Y1 は CL=10pF の SMD 3225（YIC 12M10PB/XT324-10/80）、C9/C10 は
  15pF 1608（CH、±5%）。15pF 直列 7.5pF に基板・ピン容量約 2.5pF を足して
  CL 10pF を狙う。2026-12-27 に Y1/C9/C10 を U3 直下の下面へ移した。
  実機で発振余裕・周波数偏差・ボーレート誤差を確認する。Y1 の動作温度は −40〜+125°C。
- GPIO3 は未接続（内部プルなし）。既定 eFuse では JTAG 選択に無視されるが、
  `EFUSE_STRAP_JTAG_SEL` を設定する場合は外部バイアスを検討する。
- GPIO46 は未接続で内部プルダウン依存。ダウンロードモードのノイズ余裕を上げるなら
  10kΩ プルダウンを検討する。
- J2 は在庫僅少。秋月の USB-C 16P 基板用メスは 114356 のみで直接代替なし。
- 3Dモデル・筐体高さ、U2 の SOT-223 外形（データシートに図なし）、
  J1 実物のシールドタブ嵌合（0.11mm 差を修正済みだが現物確認は必要）。
- 取り付け穴は M2 用 φ2.2mm NPTH 2ヶ所（H1=(86.2,85.6)、H2=(120.0,112.0)）。
  H1/H2 周囲半径 2.0mm を銅箔禁止ルールエリアにして φ4.0mm の M2 頭/スタンドオフを
  想定済み。実際に使うねじ・スタンドオフの頭径/外径、筐体ボス位置、締付応力は現物で確認する。

## 3. 実機・レイアウトで確認する項目

1. カメラの待機・720p ストリーミング・起動突入電流、J1 VBUS 電圧、F1/F2 のトリップ・
   復帰・温度上昇、F2 トリップ後のカメラ復帰時間
2. PC USB-C ポート（C-to-C / A-to-C）直結時の突入電流・VBUS ドロップ・ポート保護動作、
   Wi-Fi 送信ピーク同時動作、U2 入力電圧（4.3V 以上）と 3.3V リップル
3. U2 の温度上昇（Wi-Fi 連続送信＋HD カメラ、周囲温度・筐体内）、ESP32 周囲温度 65°C 以下
4. macOS/Linux/Windows の CH340G ドライバ認識、`flash_serial.py --check`、書き込み、
   `--erase`、UART0 JSON Lines 設定（`status` / `config` v1・v2 / `reboot`）
5. DTR#/RTS#/EN/GPIO0 の電源投入・データなし充電器接続・サスペンド復帰時の波形、
   R8 追加後のリセット幅、自動リセット失敗時の TP4/TP5 復旧手順
6. ESD 試験、J1 逆給電/A-A 誤接続の禁止運用、基板更新後のアンテナ禁止領域・GND 連続性・
   USB 差動ペア・電源配線幅、テストパッドからのプローブ接触、ERC/DRC/回路図パリティ
7. N16R8 の 16MB 設定へ変更する場合の `idf.py reconfigure`・ビルド・書き込み・起動と
   NVS 保持確認

## 4. 主な根拠資料

- TPS1117LVxx: https://akizukidenshi.com/goodsaffix/TPS1117LVxx.pdf
- CH340: https://akizukidenshi.com/goodsaffix/ch340.pdf
- J2 Neltron 5077CR-16: https://akizukidenshi.com/goodsaffix/5077CR-16-SMC2-BK-TR.pdf
- J1 Chang Enn USB-4AF-103BS-C: https://akizukidenshi.com/goodsaffix/USB-4AF-103BS-C.pdf
- Bourns MF-RX/72: https://www.bourns.com/docs/product-datasheets/mf-rx72.pdf
- Bourns MF-R: https://www.bourns.com/docs/Product-Datasheets/mf-r.pdf
- YIC XT324 / 12M10PB: https://akizukidenshi.com/goodsaffix/12M10PB-XT324-10-80.pdf
- 15pF 1608 コンデンサ: https://akizukidenshi.com/catalog/g/g105338/
- ESP32-S3-WROOM-1: https://akizukidenshi.com/goodsaffix/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf
- Toshiba 2SC2712-GR: 秋月商品ページ https://akizukidenshi.com/catalog/g/g100761/ を参照
- esptool Boot Mode Selection: https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/boot-mode-selection.html
