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
- Linux では GlfwSurfaceProvider が GLFW の要求拡張をそのまま返し、VulkanContext は Xlib サーフェスを作成します。Debian 13 / Xvfb で初期化に失敗し、Velox で VK_KHR_surface と VK_KHR_xlib_surface を指定すると描画できました。ネイティブハンドルに対応した拡張をプロバイダー側で保証してほしいです。設計の SDL3 は暫定的に GLFW / X11 で代替しています。
- 固定版 Lorica の quick_enforce と boundary で M0 の入口検査を実装できました。Tela、Canalis は宣言のみで動作未検証です。
