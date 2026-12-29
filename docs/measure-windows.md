# Windows の実機で測る

CI の「velox-windows-x64」を展開したフォルダーで、次の 3 つを実行します。Python 3.9.6 以上が要ります。計測の間（合わせて 1 分ほど）は、キーボードとマウスに触らないでください。

1. 開く時間と、全行を数え終わるまでの時間

   ```bat
   py -3 -X utf8 tools\measure.py run --exe .\velox.exe --build ci --configuration Release --fixtures fixtures --out result
   type result\report.md
   ```

2. キー入力から表示までの時間

   ```bat
   .\velox.exe fixtures\100MB.cpp --bench-keys > keys.txt
   type keys.txt
   ```

3. 起動の時間と、開いて増えるメモリー（5 回）

   ```bat
   for /l %i in (1,1,5) do .\velox.exe fixtures\100MB.cpp --bench-start
   ```

`result\report.md` と `keys.txt` の中身が結果です。1 の `total` と `index_ms` は 10ms 以内、2 の `median` は 4ms 以内、`p99` は 8ms 以内、3 の `first_present_ms` は 150ms 以内、`added_mb` は 50 以内が目標です。

## 測った結果

### 2026-12-29、本社 PC

ビルドは main の 1516a34（Release、MSVC）、ファイルは `100MB.cpp` です。Ryzen 9 3900X（24 スレッド）、GeForce GTX 1070（ドライバー 560.94）、SATA の SSD、Windows 11 Pro 24H2 で測りました。

| 測ったもの | 目標 | 中央値 | 99 パーセンタイル | 最大 |
|---|---|---|---|---|
| 開いて最初の画面が出るまで（20 回） | 10ms 以内 | 1.3ms | | 1.9ms |
| 全行を数え終わるまで（20 回） | 10ms 以内 | 23.7ms | | 27.6ms |
| 文字の入力（以下それぞれ 300 回） | 4ms 以内、p99 8ms 以内 | 0.40ms | 1.17ms | 1.88ms |
| 改行 | 同じ | 0.34ms | 1.08ms | 1.22ms |
| 1 文字の削除 | 同じ | 0.42ms | 1.26ms | 1.36ms |
| 取り消し | 同じ | 0.45ms | 1.34ms | 1.45ms |
| 下へ移動 | 同じ | 0.87ms | 1.86ms | 2.15ms |
| ページ送り | 同じ | 0.73ms | 1.42ms | 1.59ms |

全行を数え終わるまでが目標を超えたのは、ファイルを同期のハンドルで開いていたためです。Windows はそのハンドルへの読み込みを 1 つずつ順番に行うので、スレッドの数だけ並べても速くなりませんでした。この計測のあとで、並列に読めるように直しました。CI の Windows（4 コア）で直す前と後を交互に 4 回ずつ比べると、中央値は 28.1ms から 15.1ms になりました。直した後の実機の値は、まだ測っていません。
