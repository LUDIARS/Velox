# Velox

Velox は、どのエディタよりも速く開き、入力から描画までが速いことを目指すテキストエディタです。C++23 で書き、LUDIARS の Pictor（Vulkan 描画）、Tela（UI）、Canalis（プロジェクト解析と AI 通信）、Lorica（範囲検査とビルドの堅牢化）を使います。

- 設計書: [docs/design.md](docs/design.md)（元の設計書ページ: https://claude.ai/artifact/31ooJRiSuKwsXGsWFaQqDg ）
- 実装の手引き: [AGENTS.md](AGENTS.md)
- 現在の段階: M4（Markdown のプレビューと音声入力）。設計書の M0 から M4 までの機能が入っています。
- ライセンス: MIT（[LICENSE](LICENSE)）。下の「ライセンス」を参照。

## 動かすのに要るもの

**Windows（x64）**

- AVX2 が使える CPU（Haswell 以降の Intel、Zen 以降の AMD）。
- Vulkan が使える GPU とドライバー。`vulkan-1.dll` は GPU のドライバーと一緒に入ります。ソフトウェア描画でも動きますが、遅くなります。
- OpenSSL 3 と Visual C++ のランタイムは、配布している zip に入っています。自分でビルドしたものを別のコンピューターへ移すときは、`tools/package_windows.ps1` で一式を作ります。
- Markdown のプレビューには Microsoft Edge WebView2 ランタイム。Windows 11 には入っています。
- 任意: clangd（「言語サーバーの使い方」）、AI の API キーかローカルのモデル（「AI の使い方」）、whisper.cpp のモデル（「音声入力の使い方」）。

**Linux（x86-64）**

配布するビルドはないので、下の「ビルド」で作ります。動かすコンピューターには、Vulkan のドライバー（Mesa か GPU メーカーのもの）、libc++ 20、OpenSSL 3、libcurl、fontconfig が要ります。Ubuntu 24.04 で使うパッケージは `.github/workflows/ci.yml` にあります。

**macOS:** 対象ですが、ビルドの手順はまだありません。

## すぐに使う

**Windows:** [Releases](https://github.com/LUDIARS/Velox/releases/latest) から `velox-<版>-windows-x64.zip` を取り、好きなフォルダーに展開して `velox.exe` を起動します。インストールは要りません。署名は付けていないので、最初の起動で Windows の確認が出ることがあります。

開発中の版を使うときは、GitHub Actions の `ci` の、成功した `main` の実行から成果物 `velox-windows-x64` を取ります。

```bat
gh run list -R LUDIARS/Velox --workflow ci --branch main --status success --limit 1
gh run download <実行の番号> -R LUDIARS/Velox -n velox-windows-x64 -D velox
velox\velox.exe ファイル
```

`velox.exe` と `*.dll` は同じフォルダーに置いたままにします。成果物の `tools\` と `measure-windows.md` は時間を測るためのもので、使うだけなら要りません。

**Linux:** 下の「ビルド」の手順で作り、`build/release/bin/velox ファイル` で起動します。

## 目標

| 操作 | 目標 |
|---|---|
| 100MB を開いて最初の画面を描画し、操作できるようにする | 10ms 以内 |
| キー入力から Present まで | 4ms 以内、99 パーセンタイルで 8ms 以内 |
| アプリのコールド起動 | 150ms 以内 |

対象 OS は Windows が第一、macOS と Linux が第二です。

## できること

- 100MB 級のファイルを開いてすぐ編集。行の数え上げは裏で行い、終わるまで行番号は「≈」付きの推定値で出します。
- 入力、取り消しとやり直し（続けた入力は 1 回分）、行の複製・移動・削除、字下げ、単語単位の移動と削除、タブで複数のファイル。
- 起動済みなら、エクスプローラーや端末から開いたファイルを、動いている Velox がすぐにタブで開きます。別のウィンドウにするときは `--new-window` を付けます。
- 日本語入力。Windows は TSF、Linux は SDL3 を使い、変換中の文字を本文の中に描きます。
- UTF-8（BOM の有無）、Shift_JIS（CP932）、UTF-16 の読み書き。改行は LF と CRLF を保ち、変えることもできます。保存は一時ファイルに書いてから置き換えます。
- 外でファイルが書き換えられたら気付いて読み直します。保存していない変更があるときは、どちらを残すかを選べます。
- 行番号（相対にもできる）、桁の目盛りと縦線、ライトとダーク（OS に合わせる）、文字の大きさ、折り返し。
- 画面のパターン。標準、サクラエディタ風、本文だけの 3 つから、ライトとダークも一緒に選べます（「画面のパターン」を参照）。

- コードの色付け。最初の画面から簡易レキサーで色を付け、C++ は裏で作る構文木（tree-sitter）で型、関数、メンバー、名前空間を見分けます。10MB を超えるファイルでは見えている所の周りだけを解析します。C++ のほか、GLSL/HLSL、Python、Rust、TypeScript/JavaScript、Go、JSON、TOML、YAML、CMake に簡易レキサーの決まりがあり、設定で足せます。
- ファイル内の検索と置換。大文字と小文字、単語の単位、正規表現（`$1` で置き換えに使える）を選べ、入力のたびに一致を数え直します。正規表現の誤りはその場で知らせ、よく使う形の候補も出します。
- フォルダーを開いて、`.gitignore` を守りながら全体を検索。結果は 1 つのタブに並び、一致した行をそこで直して保存すると元のファイルに反映します。名前の一部でファイルを開くこともできます。
- プロジェクトの解析。フォルダーを開くと裏で C++ の型、関数、変数、マクロの索引を作り、定義への移動、使っている所の検索、名前からの検索、フォルダーごとの役割をまとめた概要を出します。索引は残しておき、次に開いたときは変わったファイルだけを読み直します。名前と書かれた範囲で探すので、同じ名前の定義がいくつもあるときは一覧から選びます。
- 言語サーバーとの併用。C++ で clangd が使えるときは、定義への移動と使っている所を clangd に聞き、オーバーロードやコメントの中の同じ名前を見分けます。型と説明も見られます。用意ができる前や、1 秒で答えが無いときは、自前の索引で答えます。
- AI。会話の欄（Ctrl+L）でプロジェクトについて聞けます。AI は全体の検索、定義の検索、ファイルの読み取りを自分で行い、書き換えは「AI の提案」のタブに差分で出します。まとまりごとに採用でき、採用は取り消し 1 回で戻せます。検索の結果のタブから呼ぶと、その行と前後を渡します。
- 選んだ所の書き換え（Ctrl+I）、続きのコードの候補（Ctrl+Space、または入力が止まったとき。Tab で確定）、言葉から作る正規表現の候補（手元で試して件数を添えます）、正規表現の説明。
- Markdown のプレビュー（Ctrl+Shift+V）。Windows では本文の右に並び、入力に合わせて変わった所だけを書き換え、スクロールも合わせます。Linux ではブラウザーで開きます。
- 音声入力（F9）と、声での操作（Shift+F9）。認識は whisper.cpp で、このコンピューターの中だけで行います。

主なショートカット: Ctrl+Shift+P で操作の一覧、Ctrl+Shift+L で画面とテーマを選ぶ、F10 でメニュー、Ctrl+F で検索、Ctrl+H で置換、F3 で次の一致、Ctrl+Shift+O でフォルダーを開く、Ctrl+Shift+F で全体から検索、F4 で次の結果、Ctrl+P で名前からファイルを開く、F12 か Ctrl+クリックで定義へ移動、Shift+F12 で使っている所、Alt+F12 で型と説明（言語サーバーが要る）、Ctrl+T でプロジェクトの名前から、Ctrl+Shift+M でこのファイルの定義から移動、Ctrl+Shift+V で Markdown のプレビュー、F9 を押している間は音声入力、Alt+← と Alt+→ で移動の前後へ、Ctrl+G で行へ移動、Ctrl+ホイールか Ctrl++ と Ctrl+- で文字の大きさ、Alt+↑↓ で行の移動、Alt+Z で折り返し。

## 設定

Ctrl+, で設定ファイル（Windows は `%APPDATA%\Velox\settings.toml`、Linux は `~/.config/velox/settings.toml`）を開きます。保存するとその場で反映します。

| 表 | 項目 |
|---|---|
| `[editor]` | `font`、`fallback_font`（名前の並び。TrueType のフォントだけ）、`font_size`、`line_height`、`line_numbers`、`relative_line_numbers`、`show_ruler`、`rulers`、`wrap`、`scroll_lines` |
| `[window]` | `screen`（`standard`、`classic`、`bare`）。下の「画面のパターン」にあります |
| `[theme]` | `mode`（`system`、`light`、`dark`） |
| `[theme.light]`、`[theme.dark]` | `background`、`foreground`、`muted`、`current_line`、`active_number`、`selection`、`caret`、`match`、`current_match`、`ruler`、`scrollbar`、`composition`、`panel`、`panel_border`、`field`、`accent`、`good`、`warning`、`bad`、コードの色の `comment`、`keyword`、`type`、`function`、`string`、`number`、`constant`、`preprocessor`、`property`、`namespace`（`"#RRGGBB"` か `"#RRGGBBAA"`） |
| `[[language]]` | `name`、`extensions`、`tab_width`、`insert_spaces`。色付けは `line_comments`、`block_comments`、`long_strings`（複数行の文字列）、`quotes`、`raw_strings`、`preprocessor`、`uppercase_types`、`keywords`、`types`、`constants`。言語サーバーは `server`（下の「言語サーバーの使い方」） |
| `[voice]`、`[voice.words]` | 下の「音声入力の使い方」にあります |
| `[keys]` | `"ctrl+d" = "edit.duplicate_line"` のように、キーと操作の名前。操作の名前は `src/settings/command.cpp` の表にあります |

## 画面のパターン

本文の周りに何を出すかを、3 つから選べます。どれもライトとダークの両方で使えます。

| 画面 | 設定の名前 | 出すもの |
|---|---|---|
| 標準 | `standard` | タブ、ルーラー、行番号、桁の縦線、状態の行 |
| サクラエディタ風 | `classic` | メニュー、道具の帯、タブ、1 桁ごとのルーラー、行番号、改行・タブ・全角の空白・[EOF] の記号、カーソル行の下線、状態の行 |
| 本文だけ | `bare` | 本文だけ。検索の帯や知らせは、要るときだけ出ます |

選び方は次のどれでも同じです。選ぶとすぐに変わり、設定ファイルに書き足されるので、次の起動でも同じ画面になります。

- Ctrl+Shift+L、または右下の「見た目」
- 本文を右クリック、または F10
- サクラエディタ風では、上の「設定(O)」のメニュー

「本文だけ」から戻るときも、右クリック、F10、Ctrl+Shift+L のどれかで選び直します。サクラエディタ風の配置は公開されている説明を参考にし、絵と色は Velox のために作りました。ショートカットは、どの画面でも同じです。

## 言語サーバーの使い方

C++ では、次の 2 つがそろうと clangd を裏で動かします。動いている間は、右下の言語の名前に「+ clangd」と出ます。

- `PATH` に `clangd` がある（Windows では LLVM のインストーラーか `winget install LLVM.LLVM` で入ります）。
- 開いたフォルダーに `compile_commands.json` か `compile_flags.txt` がある。`build/` と、`build/構成の名前/`、`out/build/構成の名前/` の中も見て、いちばん新しいものを使います。CMake なら、Ninja で `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON` を付けると作られます。Visual Studio のジェネレーターでは作られません。

使わないときや、ほかの言語で使うときは、設定に書きます。

```toml
[[language]]
name = "C++"
server = []

[[language]]
name = "Rust"
server = ["rust-analyzer"]
```

rust-analyzer のように、開いただけでプロジェクトの中のコード（`build.rs` など）を動かすものがあります。そのため、clangd のほかは書いたときだけ使います。clangd は、索引をプロジェクトの `.cache/clangd/` に書きます。

## AI の使い方

既定では Claude API を使います。操作の一覧の「AI の API キーを入れる」から鍵を貼り付けてください。鍵は Windows の資格情報マネージャーに入り、設定ファイルには書きません。Linux では保存できないので、終わるまで覚えておくか、環境変数 `ANTHROPIC_API_KEY` を使います。

ローカルのモデルも使えます。llama.cpp や Ollama のような OpenAI 互換の API を、設定で選びます。

```toml
[ai]
provider = "openai"
url = "http://localhost:11434/v1"
model = "qwen3-coder"
```

`[ai]` の項目は `provider`、`url`、`model`、`completion_model`（入力中の候補に使う軽いモデル）、`effort`（`low`、`medium`、`high`）です。Claude の既定は `claude-opus-5-6` と `claude-haiku-5-5` です。

送るもの:

- **会話:** 質問、選んだ所か検索の結果、開いているファイルの名前とカーソルの行、フォルダーの地図、AI が道具で読んだ中身。
- **書き換えと正規表現の候補:** 選んだ所と前後の数千文字。
- **入力中の候補:** カーソルの前後の数千文字。鍵を入れたときに聞かれ、「出す」を選んだときだけ、入力が止まるたびに送ります。

`.env` や秘密鍵のような、秘密を入れるファイルは読ませず、送りません。「このプロジェクトを AI に送らない・送る」で、プロジェクトごとに止められます。

## 音声入力の使い方

最初に、whisper.cpp のモデル（`ggml-*.bin`）を選びます。F9 を押すと、入手先を開くボタンと、ファイルを選ぶボタンが出ます。日本語には `ggml-small.bin` 以上が向いています。大きいモデルほど正確で、遅くなります。モデルは Velox には付いていません。

- **F9:** 押している間に話すと、途中の文字が薄く出て、間を空けると確定します。短く押して離すと、もう一度押すまで聞き続けます。Esc でやめます。1 区切りが取り消し 1 回で戻ります。
- **コードの中:** 「int x イコール 10 セミコロン」が `int x = 10;` になります。コメント、文字列、文章のファイルでは、言葉のまま入れます。
- **口述の途中の指示:** 先頭で「検索、」「全体検索、」「AI、」と区切って言うと、続きを探すか、AI に聞く欄に入れます。AI に送るのは、Enter を押したときです。
- **Shift+F9:** 話したことを操作の指示として聞きます。「検索 vector」「120 行目」のほか、「保存」のような操作の名前を言えます。

```toml
[voice]
model = "C:/models/ggml-small.bin"   # 書かなければ、画面で選んだもの
language = "ja"                      # en など。auto なら聞き分ける
symbols = true                       # コードの中で、記号の言葉を記号に直す

[voice.words]                        # 言葉を足す。端の空白は、隣との間を空ける
"標準出力" = "std::cout << "
```

録音はウィンドウから離れると止まります。音も、認識した文字も、外へは送りません（「AI、」と頼んで Enter を押したものを除きます）。

## Markdown のプレビューで開くもの

プレビューは、本文に書かれた HTML やスクリプトを動かさず、文字として見せます。画像は、開いているフォルダーの中のものと、`https` のものを出します。リンクは、プロジェクトの中のファイルなら Velox で、ウェブのものは既定のブラウザーで開きます。

## ビルド

x86-64（AVX2）、CMake 3.25 以上、Git、Python 3、Vulkan の開発用ファイルと glslc、OpenSSL 3 の開発用ファイル（Canalis が構成のときに探します）が要ります。Linux では libcurl も使います。依存ライブラリは初回の構成で、固定したコミットを取得します。手元のチェックアウトを使うときは `-DFETCHCONTENT_SOURCE_DIR_PICTOR=絶対パス` のように指定します。

**Windows:** Visual Studio 2026 18.12 以降（MSVC 19.52 以上）と Vulkan SDK。

```bat
cmake --preset windows
cmake --build --preset windows --target velox velox_tests --parallel
ctest --preset windows
build\windows\bin\Release\velox.exe ファイル
```

**Linux:** clang-20 と libc++-20（Canalis が libc++ 20 の機能を使います）。必要なパッケージは `.github/workflows/ci.yml` にあります。

```sh
cmake --preset release
cmake --build --preset release --target velox velox_tests
build/release/bin/velox ファイル
```

検証用に `verify`（警告をエラーにする）、`asan-ubsan`、`tsan` のプリセットがあります。`fuzz` のプリセットは、でたらめな入力で試す `velox_fuzz_*` を作ります（`tests/fuzz.sh build/fuzz/bin 60` で、全部を 60 秒ずつ試します）。見つかった入力は `fuzz/<モジュール>/corpus_<単位>/` に入れます。中身は、どの環境でも `ctest` で毎回試します。画面の要らないテストだけなら `-DVELOX_BUILD_APP=OFF` を付けると Vulkan なしでビルドできます。Tracy での計測は `-DTRACY_ENABLE=ON` です。

## モジュール

| 名前 | 役割 |
|---|---|
| `base` | スレッドプール、時計、文字コードの基本、改行の探索 |
| `text` | 本文（断片の平衡木）、ファイルのマップと安全な書き込み、文字コードの変換 |
| `layout` | 画面の段の区切りと、見えている範囲 |
| `editor` | 選択、編集の操作、取り消しの履歴 |
| `search` | 検索の式（文字列、RE2、PCRE2）と、並列の検索、置換 |
| `project` | `.gitignore` を守ったファイルの一覧と、全体の検索 |
| `syntax` | 簡易レキサー、tree-sitter の構文木、2 つを合わせた色付け |
| `lsp` | 言語サーバーの起動と、やり取り |
| `analysis` | プロジェクトの索引（Canalis のパイプライン）、定義の検索、概要 |
| `net` | HTTP の POST（Windows は WinHTTP、Linux は libcurl） |
| `ai` | Claude API と OpenAI 互換の API、AI に使わせる道具、頼み方 |
| `markdown` | Markdown を HTML のまとまりにし、変わった所を求める。プレビューのページ |
| `voice` | 話の区切り、途中と確定の認識の順番、話した言葉を記号や指示に直す |
| `speech` | マイクの録音（miniaudio）と、認識（whisper.cpp） |
| `session` | 開いている 1 つのファイル。読み込み、保存、外での変更 |
| `settings` | 設定ファイル、色、操作の一覧、ショートカット |
| `scene` | GPU を知らない「描くもの」の並び |
| `view` | 本文の画面を `scene` に並べる |
| `ui` | タブ、状態の行、操作の一覧（Tela で組む） |
| `render` | `scene` を Pictor の Vulkan で描く。字形のアトラス |
| `platform` | ウィンドウ、入力、IME、クリップボード、鍵の保存、WebView2 |
| `app` | 全体をつなぐ |

## 時間を測る

- `velox ファイル --bench` は同じファイルを 21 回開き直し、開く操作から最初の Present が戻るまでと、全行を数え終わるまでを出します。最初の 1 回は慣らしです。
- `velox ファイル --bench-keys` は入力、改行、削除、取り消し、カーソル、ページ送りを 300 回ずつ行い、入力を受けてから Present が戻るまでを出します。
- `velox ファイル --bench-start` は、プロセスができてから最初の表示までの時間と、ファイルを開いて増えたメモリーを出します。Linux では、ほかのプログラムがファイルを縮めても落ちないように中身を写すので、その分も増えます。Windows では 48MB を超えるファイルはマップしたまま使います。
- `velox ファイル --bench-index` は、スレッドの数、受け渡しの大きさ、読み方を変えて行を数え、それぞれの時間を出します。
- 集計と記録は [tools/README.md](tools/README.md)、Windows の実機での手順は [docs/measure-windows.md](docs/measure-windows.md) にあります。どちらの時間も、画面に光が出るまでの時間は含みません。

## ライセンス

Velox は MIT ライセンスです（[LICENSE](LICENSE)、Copyright (c) 2026 LUDIARS）。

取り込んでいる部品は、それぞれのライセンスに従います。LUDIARS の部品（Pictor、Lorica、Tela、Canalis）の固定するコミットと、そのほかの部品の版とライセンスは、[AGENTS.md](AGENTS.md) の「3. 自作ライブラリと固定するコミット」の表にあります。whisper.cpp のモデルは Velox に含めないので、使うモデルのライセンスを確かめてください。
