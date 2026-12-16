# Velox

Velox は、どのエディタよりも速く開き、入力から描画までが速いことを目指すテキストエディタです。C++23 で書き、LUDIARS の Pictor（Vulkan 描画）、Tela（UI）、Canalis（プロジェクト解析と AI 通信）、Lorica（範囲検査とビルドの堅牢化）を使います。

- 設計書: [docs/design.md](docs/design.md)（元の設計書ページ: https://claude.ai/artifact/31ooJRiSuKwsXGsWFaQqDg ）
- 実装の指示書: [AGENTS.md](AGENTS.md)
- 現在の段階: M0（計測と表示）に着手する前。まだコードはありません。

## 目標

| 操作 | 目標 |
|---|---|
| 100MB を開いて最初の画面を描画し、操作できるようにする | 10ms 以内 |
| キー入力から Present まで | 4ms 以内、99 パーセンタイルで 8ms 以内 |
| アプリのコールド起動 | 150ms 以内 |

対象 OS は Windows が第一、macOS と Linux が第二です。
