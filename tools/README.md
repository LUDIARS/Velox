# Velox の初回描画とロード計測

Python 3.9.6 以上の標準ライブラリだけで動作します。起動済みのプロセス内でファイルを開き直し、本文を含む最初の正常な Present 復帰と全行索引完了を別々に集計します。アプリのコールド起動や物理画面への表示完了は測りません。計測に使う実行ファイルは、対象の環境でビルド済みの信頼できる Velox を指定します。

## 実行

リポジトリのルートから実行します。既定は 100MB.cpp だけです。例のリビジョン、コンパイラ、構成は実際に使用する値に合わせてください。

Linux（X11 と Vulkan が必要）

```sh
python3 -B tools/measure.py run --exe build/release/bin/velox --build 624972c --configuration Release --compiler "Clang 19.1.7 / libc++ 19" --case all --fixtures fixtures --timeout 60 --out results-linux
```

Windows で同じ実行ファイルを再計測する場合（cmd.exe）。元の測定に使った実行ファイルを指定してください。実行ファイルの SHA-256 は新しい結果に記録されます。

```bat
py -3 -X utf8 -B tools\measure.py run --exe build\windows\bin\Release\velox.exe --build 624972c --configuration Release --compiler "MSVC 19.52.37029" --os "Windows 24H2 build 26100.9711" --cpu "AMD Ryzen 9 3900X 12C" --logical 24 --case 100MB.cpp --fixtures fixtures --timeout 60 --out results-win
```

- `--fixtures` に存在しないディレクトリを指定すると、fixtures.py の固定種で 5 ファイルを生成します。既存の場合は選択したファイルを検査し、不一致なら上書きせず停止します。省略時は一時ディレクトリに生成します。生成には約 152 MB の空き容量が必要です。
- `--case` は 1MB.cpp、10MB.cpp、100MB.cpp、giant.txt、sjis.txt または all。十進 MB です。各ファイルのサイズと SHA-256 を実行前後に照合します。この読み出しで OS キャッシュが温まり得ます。常駐は保証しません。
- 各ケースでシェルを介さず `velox FILE --bench` を起動します。タイムアウトは起動ごとに既定 60 秒です。計測中は入力しないでください。各回の間隔はビューア側で 30 ms。run=0 を検証後に除外し、連続した 1〜20 を集計します。
- `--present-limit` と `--index-limit` は既定で各 10 ms。超過は厳密な > です。閾値超過は性能の観測結果として記録します。タイムアウト、非ゼロ終了、SUBOPTIMAL、無効画像、ログ欠落、重複、異常値、条件混在は終了コード非ゼロで集計を拒否します。
- `--out` は新規ディレクトリを指定します。既定で生ログは保存しません。明示的な `--raw 新規ディレクトリ` を指定すると、完了したプロセスの標準出力と標準エラーだけをそこに保存します。失敗したプロセスの診断も含む場合があります。外部送信、CI 公開、テレメトリーは行いません。生ログや個人情報を Git に加えないでください。

## Windows の既存ログを取り込む

ビューアは起動しません。ウォームアップと 20 回の試行、完了行を含む元の標準出力、元の入力ファイル、当時の終了コードが必要です。UTF-8、BOM 付き UTF-16、CRLF に対応します。原ログのない集計表から試行値は補いません。以下の例は記載の環境で正常終了を確認した場合です。GPU は Pictor の出力から読み取ります。

```bat
py -3 -X utf8 -B tools\measure.py import-log --log warm.log --exit-code 0 --case 100MB.cpp --fixture fixtures\100MB.cpp --build 624972c --configuration Release --compiler "MSVC 19.52.37029" --os "Windows 24H2 build 26100.9711" --cpu "AMD Ryzen 9 3900X 12C" --logical 24 --out imported-win
```

取り込み元の終了コード・環境・元ファイルの対応は利用者の申告です。ログに SHA-256 は入っていないため、指定されたファイルを固定値で検証し、ログとはサイズ・行数・文字コードを照合します。ログ採取時のマシン情報に取り込み側の OS や CPU を流用しません。

## 結果と比較

- report.md に環境、ケース、サイズ、SHA-256、ビルド識別子、実行条件、全区間の中央値と最大値、閾値超過回数を記録します。samples.csv は試行別、summary.csv は区間別です。CSV の単位は ms。ケース別 JSON に比較用の条件と全試行も保存します。
- total はイベント生成から正常な Present 復帰までで、画像取得やフェンス待ちを含みます。present はその中の Present 呼び出しだけです。index_ms は同じ起点から並行する全行索引完了までで、total に加算しません。詳細はルート README の計測区間を参照してください。
- `--os`、`--cpu`、`--logical`、`--gpu` は必要時に実測環境を指定します。GPU がログと食い違う場合は拒否します。ストレージは対象ボリュームで確認できた場合だけ `--storage NVMe` 等を指定してください。速度から推測しません。未取得の値は「未確認」です。
- 比較は任意です。ケース、ハッシュ、OS、CPU、GPU、ストレージ、コンパイラ、ビルド構成、計測方法、画面条件、閾値等が一致したときだけ、現在値から基準値を引いた中央値差を出力します。ビルド識別子と実行バイナリの SHA は比較対象なので異なって構いません。未確認条件がある場合も比較を拒否します。基準なしの測定には差分を付けません。

```sh
python3 -B tools/measure.py compare baseline/100MB.cpp.json current/100MB.cpp.json
python3 -B tests/test_measure.py -v
python3 -B tests/bench.py build/release/bin/velox
```

最後のコマンドは実ウィンドウを開きます。stats.py は Velox 専用の検証・変換を担当し、従来の標準入力による集計にも対応します。metrics.py はアプリに依存しません。他のアプリは成功条件とウォームアップを独自に検証後、同じキーを持つ区間名とミリ秒の辞書の配列を summarize に渡せます。
