# 秋月電子 部品表（2026-12-18 回路改訂・2026-12-27 最適化）

> 2026-12-27 の敵対的レビューを踏まえた回路・配置最適化（49.6×31.5mm、コア 49.6×27.0mm +
> 右下取り付けタブ、両面実装、M2取り付け穴2、テストパッド14、全配線・GND ベタ）に反映済み。
> 実機検証は未実施。
> 価格・在庫は 2026-12-18 に秋月電子通商の通販ページで確認したもので、発注時に再確認する。
> リスクレビューと未確認事項は [`circuit-review-20261218.md`](circuit-review-20261218.md) を参照する。

すべての部品を秋月電子通商で揃える前提にした部品表。旧 JLCPCB 向け部品表と
SMD 化の履歴は git 履歴を参照する。

## 部品表

| 部品 | 値・仕様 | メーカー型番 | 秋月通販コード | 包装・価格（税込） | 備考 |
| --- | --- | --- | --- | --- | --- |
| U1 | ESP32-S3-WROOM-1-N16R8（Flash 16MB / PSRAM 8MB） | ESP32-S3-WROOM-1-N16R8 | [117256](https://akizukidenshi.com/catalog/g/g117256/) | 1個 ¥800 | 秋月では N8R8 が確認できず N16R8 を採用。PCBアンテナは同じ |
| U2 | 3.3V 1A 超低ドロップアウト LDO、SOT-223 | TPS1117LV33S | [117229](https://akizukidenshi.com/catalog/g/g117229/) | 5個入 ¥200 | 1=GND、2/タブ=OUT、3=IN。AZ1117CH から変更 |
| U3 | USB-UART 変換IC、3.3V、SOP-16 | CH340G | [113544](https://akizukidenshi.com/catalog/g/g113544/) | 1個 ¥50 | 12MHz 水晶が必要。DTR/RTS を自動リセットに使用 |
| J1 | USB-A メス、基板取付、スルーホール | USB-4AF-103BS-C | [111551](https://akizukidenshi.com/catalog/g/g111551/) | 1個 ¥70 | カメラ用 USB ホスト。専用フットプリント `esp_webcam:USB_A_ChangEnn_USB-4AF-103BS-C` |
| J2 | USB-C 16P メス、USB 2.0、基板取付 | 5077CR-16-SMC2-BK-TR | [114356](https://akizukidenshi.com/catalog/g/g114356/) | 1個 ¥110 | シリアル兼 5V 電源入力。在庫僅少のため発注時確認。専用フットプリント `esp_webcam:USB_C_5077CR-16_SMC2`（GCT USB4105 ベース、A1/A12/B1/B12 を 0.6×1.00mm、SH シールドスロットパッドを 1.1×2.2/1.1×1.9mm に調整） |
| Y1 | 12MHz 水晶振動子、SMD 3225、負荷容量 10pF | 12M10PB/XT324-10/80 | [130240](https://akizukidenshi.com/catalog/g/g130240/) | 4個入 ¥200 | YIC。±10ppm@25°C、温度安定度±80ppm（−40〜+125°C）、経年±3ppm/年。C9・C10 に 15pF を使用 |
| Q1, Q2 | NPN トランジスタ、SMD（SOT-23 / SC-59）、ピン 1=B・2=E・3=C | 2SC2712-GR,LF | [100761](https://akizukidenshi.com/catalog/g/g100761/) | 40個入 ¥200 | DTR/RTS 自動リセット回路。hFE 200〜400、VCEO 50V、IC 150mA |
| D1 | 赤色チップ LED、1608、625nm 15mcd | OSR50603C1E | [108274](https://akizukidenshi.com/catalog/g/g108274/) | 10個入 ¥100 | +3.3V 電源インジケーター |
| F1 | リセッタブルヒューズ 1.1A 保持 / 2.2A トリップ、72V | MF-RX110/72-0 | [113585](https://akizukidenshi.com/catalog/g/g113585/) | 1個 ¥50 | USB-C VBUS 入力保護。専用フットプリント `esp_webcam:Fuse_Bourns_MF-RX110_72`（5.1mmピッチ） |
| F2 | リセッタブルヒューズ 0.5A 保持 / 1A トリップ、60V | MF-R050 | [112628](https://akizukidenshi.com/catalog/g/g112628/) | 1個 ¥30 | カメラ VBUS 保護。専用フットプリント `esp_webcam:Fuse_Bourns_MF-R050`（5.1mmピッチ） |
| R1, R5, R6, R7 | 10kΩ、1608、±5%、1/8W | RK73B1JTTD103J | [130355](https://akizukidenshi.com/catalog/g/g130355/) | 100個入 ¥150 | R1=EN プルアップ、R5/R6=ベース抵抗、R7=GPIO0 外部プルアップ |
| R2, R3 | 5.1kΩ、1608、±1%、1/10W | RK73H1JTTD5101F | [130338](https://akizukidenshi.com/catalog/g/g130338/) | 100個入 ¥200 | USB-C CC1/CC2 個別プルダウン |
| R4, R8 | 1kΩ、1608、±5%、1/8W | RK73B1JTTD102J | [130351](https://akizukidenshi.com/catalog/g/g130351/) | 100個入 ¥150 | R4=電源 LED 限流抵抗、R8=Q1 コレクタ–EN 直列（C3 放電ピーク制限、RTS# 4mA 定格対応） |
| C1, C4, C5, C6 | 22µF、25V、X5R、2012（0805） | GRM21BR61E226ME44 | [108240](https://akizukidenshi.com/catalog/g/g108240/) | 10個入 ¥120 | C1/C5=U2・+5V 入力、C4=U2 出力、C6=カメラ VBUS。C1 は TPS1117 の入力 6.8µF 条件対応で 22µF へ増強 |
| C2, C7, C8, C11 | 100nF、100V、X7R、1608 | GRM188R72A104KA35D | [114559](https://akizukidenshi.com/catalog/g/g114559/) | 20個入 ¥150 | C2=U2 入力、C7/C8=CH340G VCC/V3、C11=U1 3V3 デカップリング |
| C3 | 1µF、25V、X6S、1608 | GRM188C81E105KA12 | [116993](https://akizukidenshi.com/catalog/g/g116993/) | 40個入 ¥120 | EN 遅延容量 |
| C9, C10 | 15pF、50V、CH（Class I）、1608 | GRM1882C1H150JA01 | [105338](https://akizukidenshi.com/catalog/g/g105338/) | 40個入 ¥100 | 12MHz 水晶（CL 10pF）の負荷容量。±5% |
| C12 | 10µF、16V、X5R、1608 | GRM188R61C106KAAL | [117202](https://akizukidenshi.com/catalog/g/g117202/) | 10個入 ¥150 | U1 3V3 ピン直近の局部バルクコンデンサ（新設） |

合計 31 部品、概算 **¥2,950（送料別）**。在庫・価格・包装数は発注時に再確認する。
取り付け穴 2ヶ所（M2 用 φ2.2mm NPTH）とテストパッド 14 ヶ所は基板のみで部品表外。
M2 ねじ・スタンドオフは含まない。
J2（114356）は 2026-12-27 時点でも在庫僅少（前回 12-18 の 113 個から減少、通販可能数は発注時に確認）。
秋月の USB-C 16P 基板用メスはこの型番のみで、ピン互換の直接代替は見当たらない。
代替する場合は 24P ミッドマウント（113235 など）への変更とフットプリント再設計が必要。

2026-12-27 の最適化で、実装面は上面（F.Cu）に U1、U2、J1、J2、F1、F2 の 6 部品、
下面（B.Cu）に U3、Y1、C1〜C12、R1〜R8、Q1、Q2、D1 の 25 部品を置く。
U3 は U1 の直下（反対面）、Y1・C9・C10 は U3 の XI/XO（pin 7/8）直下の下面へ移し、
従来 57mm 級だった水晶配線を短縮した。C1/C2/C4/C5 は U2 の VIN（pin 3）・OUT（タブ）直下へ
寄せ、+3.3V は U2 タブ周囲の F.Cu/B.Cu 局部ベタ（30.7/16.7mm²）と φ0.3/φ0.6mm 放熱ビアで
放熱・出力インピーダンスを改善した。U1 3V3（pin 2）直下に C12 10µF（1608）を追加し、
C11 100nF と合わせて局部デカップリングを強化した。R8 1kΩ は Q1 コレクタと EN の間に直列挿入し、
C3 1µF 放電時の RTS# ピーク電流を CH340G の 4mA sink 定格内へ制限する。
テストパッドは 1.0mm 露出 SMD パッド（`TestPoint:TestPoint_Pad_D1.0mm`、基板のみ・BOM 外）を
上面 6（+5V、+3.3V、GND、EN、GPIO0、J2 VBUS）、下面 8（CAM_VBUS、U0TXD、U0RXD、DTR、RTS、XI、XO、GND）に配置した。
シルク表記は上面 5V/3V/G/EN/IO/VB、下面 CM/TX/RX/DT/RT/XI/XO/G（下面は鏡像）。

基板外形は 49.6×31.5mm（コア 49.6×27.0mm + 右下タブ x=116.5〜123.6、y=110.0〜114.5、
下角 R1.5、根元内角 R1.0）。USB_DM を右基板端から 0.5mm 以上離すため、従来コア幅 49.5mm から
右端を 0.1mm 広げた。取り付け穴は M2 用 φ2.2mm NPTH 2ヶ所で H1=(86.2, 85.6)、
H2=(120.0, 112.0)。H1/H2 周囲には半径 2.0mm の銅箔ベタ禁止領域（ルールエリア、F.Cu/B.Cu）を
設定し、φ4.0mm の M2 頭/スタンドオフ直下にベタが入らないようにした。
H1/H2 は基板のみ（BOM 外）の `MountingHole` フットプリントで、ねじ・スタンドオフは含まない。

## 回路変更の要点

- ESP32-S3 の内蔵 USB はカメラ用 USB ホスト（J1、GPIO19/20）に使い、
  PC とのシリアルは CH340G を UART0（GPIO43/44）に接続する。
- USB-C（J2）の VBUS は F1 と C5 を介して +5V を作り、D+/D− を CH340G に接続する。
  CC1/CC2 の 5.1kΩ は個別に GND へ接続し、PD 交渉は行わない。
- カメラ用 USB-A（J1）の VBUS は +5V から F2 と C6 を介して供給する。
- U2 を TPS1117LV33S に変更し、入力 C1 を 22µF、出力 C4 を 22µF にして
  データシートの入出力 6.8µF 以上のセラミック条件を満たす構成にした。
- CH340G は 3.3V で動作させ、V3 を VCC に接続する（回路図用に V3 を passive 扱いした
  専用シンボル `esp_webcam:CH340G` を用意）。TXD/RXD は ESP32 の RXD0/TXD0 へ交差接続する。
- DTR/RTS は Q1/Q2 のクロスカップル回路で EN/GPIO0 を制御する自動リセットにする。
  リセットボタン・BOOT ボタンは付けず、電源の抜き差しで復旧する。
- GPIO0 に外部 10kΩ プルアップ R7、U1 の 3V3 にデカップリング C11 を追加した。
- 電源インジケーター LED は +3.3V → R4 → D1 → GND。
- シリアル設定は既存ファームウェアの UART0 JSON Lines（115200bps）をそのまま使う。

## フットプリント

秋月品データシートの寸法図と照合した結果は次のとおり。専用フットプリントは
`board/esp_webcam.pretty/` と `board/fp-lib-table` で管理する。

### 検証済み標準フットプリント

- Y1: `Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm`（YIC XT324 3.2×2.5mm 4パッド。
  パッド 1・3 が水晶、2・4 が GND）
- U3: `Package_SO:SOIC-16_3.9x9.9mm_P1.27mm`
- U2: `Package_TO_SOT_SMD:SOT-223-3_TabPin2`（タブは OUT）
- Q1/Q2: `Package_TO_SOT_SMD:SOT-23`（1=B、2=E、3=C。SC-59/SOT-23 の 2SC2712-GR に対応）
- D1: `LED_SMD:LED_0603_1608Metric`
- R1〜R8: `Resistor_SMD:R_0603_1608Metric`
- C2/C3/C7/C8/C11/C12: `Capacitor_SMD:C_0603_1608Metric`
- C1/C4/C5/C6: `Capacitor_SMD:C_0805_2012Metric`
- C9/C10: `Capacitor_SMD:C_0603_1608Metric`
- H1/H2: `MountingHole:MountingHole_2.2mm_M2_ISO7380`（φ2.2 NPTH、基板のみ・BOM 外。
  M2 ISO7380 相当の頭径を想定。周囲半径 2.0mm は銅箔禁止ルールエリア）
- TP1〜TP14: `TestPoint:TestPoint_Pad_D1.0mm`（1.0mm 露出 SMD パッド、基板のみ・BOM 外・位置ファイル外）

### 専用フットプリント（`esp_webcam` ライブラリ）

- J2: `esp_webcam:USB_C_5077CR-16_SMC2` — 標準 GCT USB4105 フットプリントは
  Neltron 5077CR-16 の推奨PCBレイアウトとパッド・穴・スロットが一致するが、
  A1/A12/B1/B12 のランドと NPTH 穴のクリアランスがプロジェクトの穴クリアランス
  0.25mm を 0.194mm しか満たさないため、当該 4 パッドの高さを 1.15mm → 1.00mm に
  短縮して専用フットプリントとして登録した。実形状での最小クリアランスは
  NPTH↔GND ベタ 0.2505mm、NPTH↔A1/A12/B1/B12 約 0.267mm、NPTH↔VBUS パッド 0.259mm。
  JLCPCB の推奨 PTH アニュラリング 0.25mm を確保するため、シールド（SH）スロットパッドを
  1.0×2.1 → 1.1×2.2mm、1.0×1.8 → 1.1×1.9mm に拡大した（スロット穴は 0.6×1.7、0.6×1.4mm のまま）。
- U1: `esp_webcam:ESP32-S3-WROOM-1` — 標準の `RF_Module:ESP32-S3-WROOM-1` をベースにする。
  サーマル穴 12 本はフットプリント内の PTH パッドではなく、基板の GND ビア
  （φ0.6mm パッド / φ0.3mm ドリル）として配置し、EPAD・GND プレーンへ接続する
  （JLCPCB の drill 分類を ViaDrill に揃えるため）。外周パッド・ピン1・アンテナ禁止領域は一致。
  EPAD にはデータシート推奨の 3×3 分割ペースト開口（0.9×0.9mm×9、F.Paste）を実装済み。
- J1: `esp_webcam:USB_A_ChangEnn_USB-4AF-103BS-C` — `USB_A_Connfly_DS1095` をベースに、
  シールド穴の Y オフセットを 2.71mm → 2.60mm（現行 -C データシート値）、
  シグナル穴径を 0.90mm に調整。4-φ0.90mm、ピッチ 2.50/2.00/2.50mm、取付穴 φ2.30mm×2
  （間隔 13.14mm）。現物での嵌合確認は残る。
- F1: `esp_webcam:Fuse_Bourns_MF-RX110_72` — パッド間隔 5.1mm、穴 φ1.1mm、
  本体幅 10.84mm・厚み 3.1mm。MF-RX110/72-0 用。
- F2: `esp_webcam:Fuse_Bourns_MF-R050` — パッド間隔 5.1mm、穴 φ0.8mm、
  本体幅 7.9mm・厚み 3.1mm。MF-R050 用。

## 未確認・残る確認

詳細なリスクと実測項目は [`circuit-review-20261218.md`](circuit-review-20261218.md) に整理した。
主なものは次のとおり。

- N16R8 は Flash 16MB だが、ファームウェアの `sdkconfig.defaults` は
  `CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y` のまま（8MB 設定でも先頭 8MB で動作は可能）。
  16MB 設定・パーティションコメント・書き込みツールのフォールバック値の統一は別途必要。
- F1/F2 の PTC 保持電流は温度で低下する（F1 1.10A@23°C→0.89A@40°C、F2 0.50A@23°C→
  0.41A@40°C）。カメラの実測電流・突入電流・VBUS 電圧降下・トリップ復帰は未確認。
- USB 入力の突入電流（C1/C4/C5/C6 合計）と CH340G の既定ディスクリプタ 98mA は
  実負荷（ESP32＋カメラ）と不整合。PC ポート給電時の挙動と供給能力の確認が必要。
- TPS1117LV33S の放熱（θJA=140°C/W、放熱なし許容損失 0.714W@25°C、500mA で 0.85W）と
  U1 周囲温度上限 65°C（R8 系）は基板レイアウト後に実測確認する。
- CH340G の RTS#/DTR# 端子電流（C3 放電ピーク）、Windows の自動リセットタイミング、
  電源投入時・データなし充電器接続時の DTR/RTS 挙動、ドライバは実機確認が必要。
- ボタンなしのため自動リセット失敗時に手動ダウンロードモードへ入る手段がない。
- ESD 保護、カメラ VBUS の逆流防止・電流制限スイッチは省略。J1 と PC を A-A ケーブルで
  接続しない運用を守る。
- 3Dモデル・筐体高さ、U2 の SOT-223 外形（データシートに図なし）、J2 の在庫・調達性、
  秋月の在庫・価格は発注・レイアウト時に再確認する。
- Y1 は 10pF 負荷の SMD 3225 に変更し、C9/C10 を 33pF ラジアルから 15pF 1608 に
  変更した（15pF 直列 7.5pF + 配線・ピン容量約 2.5pF で CL 10pF を狙う）。
  発振余裕・周波数偏差・CH340G のボーレート誤差は実機で確認する。
- 基板は 49.6×31.5mm（コア 49.6×27.0mm + 下タブ）、31 部品（上面 6・下面 25）+ 取り付け穴 2 +
  テストパッド 14（基板のみ）、F.Cu/B.Cu の GND ベタ（一部区間に局所 +3.3V ベタ）で全配線済み。
  ERC 0・DRC 0 件・未配線 0・回路図等価性 0（2026-12-27、KiCad 10.0.8）。
  テストパッドのシルク表記: 上面 `5V 3V G EN IO VB`、下面 `CM TX RX DT RT XI XO G`。
  C3 は配置が稠密なためリファレンス文字をシルク非表示とし、BOM/位置情報で識別する。
  実機での動作・発熱・電源・USB 通信は未確認。
