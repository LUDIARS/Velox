# 自作ライブラリへの要望

Velox の実装中に見つかった、Pictor・Tela・Canalis・Lorica に足りないものを書きます。ライブラリ本体はこのリポジトリからは直しません。

設計の時点で分かっているもの（docs/design.md「自作ライブラリの組み込み」より）:

| ライブラリ | 足りないもの | 必要になる段階 |
|---|---|---|
| Canalis | HTTP クライアントが応答を全部読んでから返すため、AI のストリーミング（SSE）受信がない | M3 |
| Pictor | 文字の整形（合字や複雑な文字の配置）がなく、カーニングまで | 合字が要るとき |
| Tela | テキスト欄が値全体を 1 つの文字列で持つため、本文には使えない（本文は Velox が Pictor で直接描く） | 制約として受け入れ済み |

## M0 で確認した点

- Pictor 1f73de5 は Win32 ハンドルから Vulkan サーフェスを作れます。HWND を渡す ISurfaceProvider は Velox で実装しました。デスクトップ版の CMake は Win32 直結時も GLFW を探すので、プロバイダーを個別に無効化できるオプションを希望します。
- Linux では GlfwSurfaceProvider が GLFW の要求拡張をそのまま返し、VulkanContext は Xlib サーフェスを作成します。Debian 13 / Xvfb で初期化に失敗し、Velox で VK_KHR_surface と VK_KHR_xlib_surface を指定すると描画できました。ネイティブハンドルに対応した拡張をプロバイダー側で保証してほしいです。（M1 で SDL3 に替え、GLFW は使わなくなりました。）
- 固定版 Lorica の quick_enforce と boundary で M0 の入口検査を実装できました。Tela、Canalis は宣言のみで動作未検証です。

## M1 で確認した点

| ライブラリ | 足りないもの | Velox での当面の対処 |
|---|---|---|
| Pictor | `FontLoader` が `.ttc` の最初の書体だけを読む。Windows の「MS ゴシック」以外の書体（MS P ゴシックなど）や Yu Gothic の一部の太さを選べない。書体の番号を渡せるとよい | 最初の書体でないフォントは使わず、次の候補に進む |
| Pictor | 輪郭が CFF（`.otf`）のフォントを読めない | 使えないフォントとして飛ばす |
| Pictor | GLFW を使わない構成でも CMake が GLFW を探し、無ければ取りに行く。`PICTOR_WITH_GLFW=OFF` のような切り替えがほしい | そのまま（Velox は GLFW を呼ばない） |
| Tela | 入力欄が IME の変換中の文字を受け取れない | 変換中の文字を値に挟んで宣言し直し、確定した文字だけを Tela に渡す |
| Tela | 画面の大きさが 16,777,216 画素までに限られ、8K の画面に届かない | 部品を置く範囲を上限に合わせて縮める |
| Tela | 長い一覧で、選んだ行が見える所までスクロールさせる手段が無い | 見える分の行だけを宣言する |

## M3 で確認した点

| ライブラリ | 足りないもの | Velox での当面の対処 |
|---|---|---|
| Canalis | パイプラインだけを使うときも、構成に OpenSSL 3 が要り、Boost を取りに行く。通信を使わない構成を選べるとよい | OpenSSL を入れ、Boost には空のフォルダーを渡す |
| Canalis | libc++ 19 以前でビルドできない（`std::from_chars` の `double` 版を使う） | Linux のビルドを clang-20 と libc++-20 に上げた |
| Canalis | HTTP クライアントが応答を全部読んでから返し、途中で取り消せない。AI の答えを届いた分から見せられない | AI の通信は `net` に書いた（Windows は WinHTTP、Linux は libcurl） |
| Canalis | グラフの保存先が Kuzu だけで、その Kuzu は開発が終わっている | 索引は Canalis の `JsonlRawSink` で JSONL に残し、探すときはメモリー上の表を使う |
