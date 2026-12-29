# Windows の実機で測る

CI の「velox-windows-x64」を展開したフォルダーで、次の 2 つを実行します。Python 3.9.6 以上が要ります。計測の間（合わせて 1 分ほど）は、キーボードとマウスに触らないでください。

1. 開く時間と、全行を数え終わるまでの時間

   ```bat
   py -3 -X utf8 tools\measure.py run --exe velox.exe --build ci --configuration Release --fixtures fixtures --out result
   type result\report.md
   ```

2. キー入力から表示までの時間

   ```bat
   velox.exe fixtures\100MB.cpp --bench-keys > keys.txt
   type keys.txt
   ```

`result\report.md` と `keys.txt` の中身が結果です。1 の `total` と `index_ms` は 10ms 以内、2 の `median` は 4ms 以内、`p99` は 8ms 以内が目標です。
