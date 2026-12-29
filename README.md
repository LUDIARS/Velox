# Velox

Velox は、どのエディタよりも速く開き、入力から描画までが速いことを目指すテキストエディタです。C++23 で書き、LUDIARS の Pictor（Vulkan 描画）、Tela（UI）、Canalis（プロジェクト解析と AI 通信）、Lorica（範囲検査とビルドの堅牢化）を使います。

- 設計書: [docs/design.md](docs/design.md)（元の設計書ページ: https://claude.ai/artifact/31ooJRiSuKwsXGsWFaQqDg ）
- 実装の手引き: [AGENTS.md](AGENTS.md)
- 現在の段階: M0（計測と表示）。読み取り専用で開いて、スクロールとカーソル移動ができます。Windows 実機（Ryzen 9 3900X、GTX 1070）で、100MB を開いて最初の画面を出すまで 20 回とも 10ms 以内（中央値 0.74ms、最大 0.93ms）でした。

## 目標

| 操作 | 目標 |
|---|---|
| 100MB を開いて最初の画面を描画し、操作できるようにする | 10ms 以内 |
| キー入力から Present まで | 4ms 以内、99 パーセンタイルで 8ms 以内 |
| アプリのコールド起動 | 150ms 以内 |

対象 OS は Windows が第一、macOS と Linux が第二です。

## M0 を動かす

x86-64（AVX2）、Vulkan 1.2 以上に対応するドライバー、Vulkan SDK（glslc を含む）、CMake 3.24 以上、Git、Python 3 が必要です。初回の構成で固定コミットを取得します。手元のチェックアウトは `-DFETCHCONTENT_SOURCE_DIR_PICTOR=絶対パス` で指定できます。LORICA と TRACY も同様です。既定フォントは Pictor の fonts/default.ttf で、実行時にもこのファイルを読みます。別の TrueType フォントは `-DVELOX_FONT=絶対パス` で指定します。

### Windows（MSVC 19.52 以上）

Visual Studio 2026 18.12 以降と Visual Studio 18 2026 ジェネレーター対応の CMake 4.2 以上を導入し、 x64 開発者用コマンドプロンプトで、ローカル NVMe 上の作業ディレクトリから実行します。以下は cmd.exe 用です。

```bat
cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DTRACY_ENABLE=OFF
cmake --build build --config Release --target velox velox_tests --parallel
ctest --test-dir build -C Release --output-on-failure
python tools/fixtures.py fixtures
build\Release\velox.exe fixtures\100MB.cpp
build\Release\velox.exe fixtures\100MB.cpp --bench > warm.log
python tools/stats.py < warm.log > warm-stats.txt
python tests/bench.py build\Release\velox.exe
```

ASan は Visual Studio の AddressSanitizer を導入し、別ディレクトリで構成します。

```bat
cmake -S . -B asan -G "Visual Studio 18 2026" -A x64 -DTRACY_ENABLE=ON -DCMAKE_CXX_FLAGS="/EHsc /fsanitize=address"
cmake --build asan --config Release --target velox velox_tests --parallel
ctest --test-dir asan -C Release --output-on-failure
asan\Release\velox.exe fixtures\100MB.cpp --bench > asan-warm.log 2> asan-stderr.log
python tools/stats.py < asan-warm.log > asan-stats.txt
```

### Linux（Clang と libc++ 各 18 以上）

X11、GLFW 3、Xrandr の開発パッケージと CP932 対応の iconv が必要です。Debian 13 での例です。

```sh
CXX=clang++-19 cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-stdlib=libc++
cmake --build build --target velox velox_tests --parallel 4
ctest --test-dir build --output-on-failure
python3 tools/fixtures.py fixtures
build/velox fixtures/sjis.txt
build/velox fixtures/100MB.cpp --bench > warm.log
python3 tools/stats.py < warm.log
```

ASan は別の構成で `-DCMAKE_CXX_FLAGS="-stdlib=libc++ -fsanitize=address -fno-omit-frame-pointer"` を指定します。TSan は address を thread に替え、velox_tests を単独で実行できます。Tracy v0.11.1 は `-DTRACY_ENABLE=ON` でローカル計測用に有効にできます。既定は無効です。

### 操作と計測

- ファイルを引数に起動し、矢印で移動、ホイールでスクロール、PageUp / PageDown でページ移動、F5 で同じファイルを開き直します。Esc で終了します。編集や保存はありません。
- タイトルの ~ は先頭 64 KiB の平均行長による推定です。確定後は LF 数 + 1 を表示します。空ファイルも 1 行です。表示は 96 桁 × 32 行で、巨大行も表示幅で折り返します。
- **表示中は入力ファイルを変更・切り詰めしないでください。** Linux のマップで外部からの切り詰めが起こると SIGBUS のおそれがあります。変更監視は未実装です。UTF-8 を優先し、先頭サンプルが不正なら Shift_JIS（CP932）として表示範囲だけ変換します。先頭が ASCII のみの場合は誤判定し得ます。
- 生成先には新しいディレクトリ名を指定します。1MB.cpp、10MB.cpp、100MB.cpp は十進 MB、giant.txt は先頭行が 40,000,000 バイト、sjis.txt は日本語の CRLF テキストです。
- `--bench` は最初の表示と全体集計を run=0 とし、同じプロセスで 30 ms の間隔を置いて F5 と共通の経路で 20 回開き直します。計測中は操作しません。OS キャッシュの常駐は保証しません。
- ログの単位は ms です。total は開くイベント生成から最初の正常な Present 復帰まで、dispatch は処理開始まで、mmap は open とマップ、encoding_ms は判定、prepare は推定とワーカーへの受け渡しなど、split は表示行作成、glyph はグリフ配置、acquire は画像取得とフェンス待ち、submit は取得後からキュー提出、present は Present 呼び出しです。index_ms は開くイベントから別スレッドの全行集計完了までの経過時間です。total と並行するため加算しません。画面への実表示時刻は含みません。
- 集計には run=0 のウォームアップ、run=1〜20 の順序通りの open と index、完了行が必要です。各 open は対象ファイルの先頭画面を新たに構成し、本文グリフが 1 個以上あり、有効な画像への提出と Present が成功した場合に限ります。カーソル、スクロールバー、代替グリフは本文数に含めません。取得・提示時の SUBOPTIMAL や途中の操作は計測失敗とし、遅い試行を選別しません。通常の閲覧では空ファイルも開けます。
- total はフェンス待ち、画像取得、Present 内の待機も含みます。index 完了後の再描画と次の試行までの 30 ms は除外します。queued=1 はキューへの受理を示し、物理ディスプレイへの表示完了は保証しません。実ウィンドウを使う追加テストは Linux では `python3 tests/bench.py build/velox` です。
