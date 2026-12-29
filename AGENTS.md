# Velox 実装の手引き

この文書は、Velox の実装を担当する人とエージェントのための手引きです。2026-12-29 に K.M. が「Velox は Claude が実装する」と決めたので、それまでの Astra 向けの指示（M0 だけを作る、マージは K.M. が行う）を今の進め方に書き直しました。

設計の全体は `docs/design.md` にあります。最初に全部読んでください。設計書にない判断が要るときは、K.M. の目的、目に見える結果、取り消せない操作に関わるものだけ K.M. に尋ね、それ以外は決めて PR に理由を書きます。

## 1. Velox とは

Velox は、K.M. が作る超高速テキストエディタです。目標は「どのエディタよりも、開く・入力する・描画するが速い」ことです。段階（M0〜M4）と完了条件は設計書の「開発の進め方」、速さの目標は「性能目標と計測方法」にあります。

## 2. 決まっていること（変えないこと）

K.M. が決めた事項です。変える必要があると思ったら、変えずに理由を K.M. に伝えてください。

| 項目 | 決定 |
|---|---|
| 名前 | Velox |
| 言語 | C++23。MSVC 19.52 以上（Visual Studio 2026 18.12 以降）と Clang 20 以上（libc++ 20 以上。Canalis が使う `std::from_chars` の浮動小数点版が要るため） |
| ISO C++23 の指定 | Lorica の `lorica_use_iso_cxx23()` を使い、MSVC でも `/std:c++23` にする（`/std:c++latest` にしない） |
| 対象 OS | Windows が第一。macOS と Linux は第二 |
| 描画 | 自作ライブラリ Pictor で、Windows も Vulkan で描く（D3D12 は使わない） |
| ウィンドウと入力 | Win32 を直接使う（IME は TSF） |
| 「10ms で開く」の定義 | 起動済みの Velox で開く操作をしてから、最初の画面が描画されて操作できるようになるまで。アプリのコールド起動は含まない |
| 依存ライブラリ | LUDIARS の Pictor・Tela・Canalis・Lorica を、コミットを固定して取り込む |
| 正規表現 | RE2 を既定、先読みなどは PCRE2（M2 以降） |
| AI | Claude API を既定、ローカルモデルにも差し替え可能（M3 以降） |
| 言語対応 | 拡張子ごとのハイライトと解析の設定で対応。最初は C++ だけ（M2 以降） |
| 音声認識 | ローカル（whisper.cpp）だけ（M4） |

## 3. 自作ライブラリと固定するコミット

4 つとも GitHub の LUDIARS 組織にある公開リポジトリです。2026-12-16 時点の main の先頭に固定しています。版を上げるときは、上げた版でビルドとテストを通し、この表と CMake を同じ PR で直します。

| ライブラリ | リポジトリ | 固定するコミット | Velox での役割 | 使い始める段階 |
|---|---|---|---|---|
| Pictor | https://github.com/LUDIARS/Pictor | `0e5539463e2cec4060542cc09522b7f0f9a91e1c` | 本文と UI の GPU 描画、グリフアトラス（`pictor/surface/vulkan_context.h`、`pictor/text/text_rasterizer.h`） | M0 |
| Lorica | https://github.com/LUDIARS/Lorica | `bf6e494bb709b9c567e1f73c40968e35553dffe1` | 範囲検査（`Lorica::boundary`）、契約、`lorica_harden_target`、C++23 指定 | M0 |
| Tela | https://github.com/LUDIARS/Tela | `fcb8d9339bf2f8fa1b36957fc7c646484da263aa` | 本文以外の UI（コマンドパレット、設定など） | M1 |
| Canalis | https://github.com/LUDIARS/Canalis | `a8845de9f720d5f467b4c361988be04d3f731d79` | プロジェクト解析と AI 通信（C++ 版は `native/`） | M3 |

ほかに取り込む部品も、`cmake/VeloxDependencies.cmake` でコミットを固定しています。

| 部品 | 版 | 使う所 | ライセンス |
|---|---|---|---|
| Tracy | v0.11.1 | 計測（既定では組み込まない） | BSD-3-Clause |
| toml++ | v3.5.2 | 設定ファイル | MIT |
| RE2 | 2023-03-01（abseil に依存しない最後の版） | 正規表現の既定 | BSD-3-Clause |
| PCRE2 | 10.50 | 先読みや後方参照のある正規表現 | BSD-3-Clause |
| tree-sitter | v0.27.3 | 構文木 | MIT |
| tree-sitter-cpp | v0.23.4 | C++ の文法 | MIT |
| nlohmann/json | v3.11.3（Canalis と同じ版） | 索引と AI のやり取り | MIT |
| MD4C | 0.6.0 | Markdown の解析 | MIT |
| WebView2 SDK | 1.0.4443.33（NuGet。SHA-256 で確かめる） | Windows のプレビュー | BSD-3-Clause |
| miniaudio | 0.11.26 | 録音 | MIT-0 |
| whisper.cpp | v1.9.6 | 音声の認識。モデルは含めない | MIT |
| SDL | 3.4.22 | Linux と macOS のウィンドウ | Zlib |

取り込み方で分かっていること:

- **Pictor:** README の組み込み方は `add_subdirectory` して `pictor` にリンクする形です。`PICTOR_BUILD_DEMO` と `PICTOR_BUILD_TESTS` は既定で ON なので、Velox からは OFF にしてください。Vulkan SDK が要り、GLFW が見つからなければ自分で取りに行きます。x86 では AVX2 を前提にしています。
- **Lorica:** `cmake_minimum_required(VERSION 3.24)`。`Lorica::boundary` はヘッダーだけ、`Lorica::contracts` は共有ライブラリです。
- **Tela:** `Tela::Core` の Runtime で組み立てと操作を行い、`Tela::GpuFrame` の `plan_gpu_frame` が返す並びを Velox の描画（`ui/panel.cpp`）で描きます。Tela の GPU 描画（`TELA_BUILD_GPU`）は使いません。
- **Canalis:** `native/` は Lorica を別のコミット（`cab4f12086e30484f249d1b4aa479bf7cdec13a9`）で取りに行きます。親が先に同じ名前 `lorica` で `FetchContent_Declare` するか `Lorica::boundary` を作っていれば、そちらを使います。Velox 全体で Lorica を 1 つにするため、Velox 側で先に Lorica を宣言してください。使うのはパイプライン（Source、Transform、Sink）と JSONL の書き出しだけです。構成のときに OpenSSL 3 を探し、Boost を取りに行くので、Boost は空のフォルダーを渡して止めています（`cmake/VeloxDependencies.cmake`）。

**ライブラリ自体には手を入れないでください。** 直す必要があるもの（例: Canalis の SSE ストリーミング受信、Pictor の GLFW 依存）が見つかったら、`docs/lib-requests.md` に「どのライブラリの、何が足りず、どう直したいか」を書いて報告してください。

## 4. 作業の決まり

- 作業は `main` から切ったブランチで行い、PR で出します。`main` に直接 push しません。
- **マージ:** CI がすべて通った PR はマージしてよい（K.M. の決まり）。CI の無い PR、失敗や飛ばされた検査のある PR は K.M. に確認します。
- UI スレッドでは、表示範囲に比例する処理だけを行います。ファイル全体に比例する処理は持ち込みません。
- ファイル I/O とパースのエラーは、例外ではなく `std::expected` で返します。
- C++ の書き方は [LUDIARS/AIFormat の cpp/RULE_CODE_CPP.md](https://github.com/LUDIARS/AIFormat/blob/main/cpp/RULE_CODE_CPP.md) に従います。要点は次のとおりです。
  - Clang と MSVC の両方でビルドできること。
  - 継承より concept。null を取りうるかを型で表し、値の前提は Lorica の契約で 1 回だけ書く。
  - ドメインをコメントに書く。1 ファイルは 1,000 行で見直し、3,000 行を超えない。モジュールは互いに疎で、単独でビルドと再利用ができる。
- 秘密情報（API キーなど）をリポジトリに入れません。
- 計測値は、測った場所（Windows 実機、CI、Linux のソフトウェア描画）を必ず添えます。CI や Linux の値を Windows 実機の結果として書きません。

## 5. 確認のしかた

CI（`.github/workflows/ci.yml`）が、Linux の Clang（通常、AddressSanitizer と UBSan、ThreadSanitizer、libFuzzer でのでたらめな入力）と Windows の MSVC でビルドとテストを行います。手元での動かし方は README.md にあります。

## 6. PR の書き方

1. **Before / After:** 作業前と作業後で、何ができるようになったか。
2. **計測結果:** 環境と一緒に表で。測れていないものは「未計測」と書く。
3. **決めたこと:** 設計書にない選択と、その理由。
4. **ライブラリへの要望:** `docs/lib-requests.md` に書いたものの要約。
5. **確かめていないこと。**
