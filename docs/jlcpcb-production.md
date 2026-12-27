# JLCPCB 基板製造データ

2026-12-27 時点の `board/esp_webcam.kicad_pcb` から、JLCPCB の基板製造（PCB fabrication）へ
アップロードする Gerber / Excellon データを生成した手順と確認結果をまとめる。
部品は秋月電子で揃える前提であり、**本データは基板製造のみ**。JLCPCB の SMT 実装は対象外。

## 生成物（`board/production/`、Git 管理外）

`board/production/` は `.gitignore` の `production/` によりコミットされない。

- `board/production/esp_webcam-jlcpcb.zip`
  - JLCPCB にアップロードする Gerber / ドリルデータ一式
  - F.Cu / B.Cu / F.Mask / B.Mask / F.Paste / B.Paste / F.Silkscreen / B.Silkscreen / Edge.Cuts
  - PTH / NPTH の Excellon ドリルと Gerber job ファイル
- `board/production/esp_webcam/` — 上記 zip の展開内容
- `board/production/drill_report.txt` — ドリル穴数・スロット・NPTH の内訳
  （PTH 103 穴・NPTH 4 穴。φ0.30 mm ビア 89 本を含む）
- `board/production/dfm_check.txt` — JLCPCB 能力との照合メモ
- `board/production/esp_webcam-bom-akizuki.csv` — 秋月電子で手実装する場合の BOM（参考）
- `board/production/esp_webcam-positions.csv` — 部品位置（参考。JLCPCB SMT 用 CPL ではない）

## 発注時の指定（推奨）

- PCB 種類: 2 層、FR-4、板厚 1.6 mm、銅箔 1 oz
- 外形: 49.6 × 31.5 mm（コア 49.6 × 27.0 mm + 右下取り付けタブ）
- 最小配線幅 / 間隔: 0.20 mm / 0.20 mm（設計ルール。JLCPCB 2 層 1 oz の 0.10 mm 以上に適合）
- ビア: φ0.30 mm ドリル / φ0.60 mm パッド
- インピーダンス制御: なし
- キャスタレーション / エッジメッキ: なし
- 電気テスト: あり
- 表面処理: 鉛フリー HASL または ENIG（USB-C の SMD パッドを平坦にしたい場合は ENIG 任意）
- PCB 実装（SMT / THT）: **No（基板のみ）**
  - BOM は秋月電子の通販コード・型番で、LCSC 部品番号を持たない
  - 両面 SMD 実装用のフィデューシャルやパネル治具穴は追加していない
  - 49.6 × 31.5 mm と 50 × 50 mm 未満のため、注文画面のパネル化・小基板取扱を確認する

## 製造データの再生成

リポジトリ直下で KiCad 10.0.8 の `kicad-cli` を実行する。

```sh
rm -rf board/production
mkdir -p board/production/esp_webcam

kicad-cli pcb export gerbers \
  --output board/production/esp_webcam \
  --layers "F.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts" \
  --check-zones \
  board/esp_webcam.kicad_pcb

kicad-cli pcb export drill \
  --output board/production/esp_webcam \
  --format excellon --excellon-separate-th --excellon-units mm \
  --excellon-zeros-format decimal --excellon-oval-format alternate \
  --drill-origin absolute \
  --generate-report --report-path board/production/drill_report.txt \
  board/esp_webcam.kicad_pcb

(cd board/production/esp_webcam && zip -q -r ../esp_webcam-jlcpcb.zip .)

kicad-cli sch export bom \
  --output board/production/esp_webcam-bom-akizuki.csv \
  --fields "Reference,Value,Footprint,MPN,Manufacturer,AkizukiSKU,AkizukiURL,SupplierURL,QUANTITY" \
  --labels "Refs,Value,Footprint,MPN,Manufacturer,AkizukiSKU,AkizukiURL,SupplierURL,Qty" \
  --group-by "Value,Footprint,MPN,Manufacturer,AkizukiSKU,AkizukiURL,SupplierURL" \
  --sort-field Reference \
  board/esp_webcam.kicad_sch

kicad-cli pcb export pos \
  --format csv --units mm --side both \
  --output board/production/esp_webcam-positions.csv \
  board/esp_webcam.kicad_pcb
```

検証コマンド:

```sh
report_dir=$(mktemp -d)
kicad-cli sch erc --exit-code-violations --output "$report_dir/erc.rpt" board/esp_webcam.kicad_sch
kicad-cli pcb drc --schematic-parity --refill-zones --exit-code-violations \
  --output "$report_dir/drc.rpt" board/esp_webcam.kicad_pcb
```

## 確認結果（2026-12-27）

- 回路図 ERC: 0 エラー / 0 警告
- PCB DRC: 0 件、未配線 0、回路図等価性 0、フットプリントエラー 0
- 基板: 2 層、板厚 1.6 mm、外形 49.6 × 31.5 mm、閉じた単一アウトライン、面積 1370.40 mm²
- アウトライン: タブ根元の内角 R1.0 mm、タブ下角 R1.5 mm
- 配線幅: 最小 0.20 mm（電源 0.40 mm）、設計クリアランス 0.20 mm を DRC で確認
- ビア: 89 本（φ0.30 mm ドリル / φ0.60 mm パッド、GND 56 本・+3.3V 8 本・信号/電源 25 本。
  うち U1 サーマル 12 本と GND ステッチ/配線ビアを含む）
- ビア穴間の最小エッジ間隔: 0.455 mm（JLCPCB のビア穴間 0.20 mm 以上に適合）
- 部品 PTH パッドの最小アニュラリング: 0.25 mm（J2 シールドスロット。JLC 推奨 0.25 mm 以上）
- メッキスロット: 4 本（0.60 × 1.70 mm、0.60 × 1.40 mm。幅 0.50 mm 以上、長さ 2×幅以上）
- NPTH: 0.65 mm × 2（J2 位置決め）、2.20 mm × 2（H1/H2 M2 取り付け穴）
- 取り付け穴: H1=(86.2, 85.6)、H2=(120.0, 112.0)、φ2.2 mm NPTH、基板のみ（BOM 外）。
  周囲半径 2.0 mm は F.Cu/B.Cu の銅箔禁止ルールエリア
- テストパッド: TP1〜TP14（1.0 mm 露出 SMD、`TestPoint:TestPoint_Pad_D1.0mm`、基板のみ）。
  上面 6（+5V、+3.3V、GND、/EN、/GPIO0、J2 VBUS）、下面 8（/CAM_VBUS、/U0TXD、/U0RXD、
  /CH340_DTR、/CH340_RTS、/XI、/XO、GND）。BOM・位置 CSV から除外
- 部品数: 31（上面 6・下面 25）、秋月 SKU 17 行。BOM CSV の数量合計 31、位置 CSV 31 行
- 銅箔の基板端クリアランス: 0.50 mm 以上（DRC の基板端クリアランス規則に適合）
- シルクスクリーンの参照文字: 最小高さ 1.0 mm / 線幅 0.15 mm
  - 標準 KiCad フットプリント由来のシルク外形線 0.12 mm が残るが、JLCPCB では細くなる可能性がある程度
  - テストパッドのシルク表記: 上面 `5V 3V G EN IO VB`、下面 `CM TX RX DT RT XI XO G`（下面は鏡像）
  - C3 は配置稠密のためリファレンス文字をシルク非表示（BOM・位置 CSV で識別）

## 未確認・注意

- 生成データの JLCPCB への実アップロードと、注文画面の DFM プレビュー確認は未実施。
- 実機での動作、USB 給電・発熱・コネクタ嵌合は未確認。
- M2 取り付けねじ・スタンドオフは付属しない。φ4.0 mm の頭/スタンドオフを想定したクリアランスであり、
  実際の使用部品で確認する。
- JLCPCB の SMT 実装を依頼する場合は、LCSC 調達可能な部品への置換、BOM の LCSC 化、
  CPL の整備、フィデューシャル追加など別途作業が必要。
