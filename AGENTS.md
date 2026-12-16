# Velox 実装指示書（Astra 向け）

この文書は、Velox の実装を担当するエージェント（Astra）への指示書です。このリポジトリ以外の会話や経緯は見ていない前提で書いています。ここと `docs/design.md` に書かれていないことを決める必要が出たら、自分で決めずに「未決事項」として報告してください。

## 1. Velox とは

Velox は、K.M. が作る超高速テキストエディタです。目標は「どのエディタよりも、開く・入力する・描画するが速い」ことです。設計の全体は `docs/design.md` にあります。最初に全部読んでください。

今回お願いするのは、設計書の **M0（計測と表示）** です。M1 以降（編集、ハイライト、検索、AI、プレビュー、音声）には手を付けないでください。

## 2. 決まっていること（変えないこと）

K.M. が決めた事項です。変える必要があると思ったら、変えずに理由を報告してください。

| 項目 | 決定 |
|---|---|
| 名前 | Velox |
| 言語 | C++23。MSVC 19.52 以上（Visual Studio 2026 18.12 以降）と Clang 18 以上（libc++ 18 以上） |
| ISO C++23 の指定 | Lorica の `lorica_use_iso_cxx23()` を使い、MSVC でも `/std:c++23` にする（`/std:c++latest` にしない） |
| 対象 OS | Windows が第一。macOS と Linux は第二 |
| 描画 | 自作ライブラリ Pictor で、Windows も Vulkan で描く（D3D12 は使わない） |
| ウィンドウと入力 | Win32 を直接使う（IME は TSF。M0 では IME は不要） |
| 「10ms で開く」の定義 | 起動済みの Velox で開く操作をしてから、最初の画面が描画されて操作できるようになるまで。アプリのコールド起動は含まない |
| 依存ライブラリ | LUDIARS の Pictor・Tela・Canalis・Lorica を、コミットを固定して取り込む |
| 正規表現 | RE2 を既定、先読みなどは PCRE2（M2 以降） |
| AI | Claude API を既定、ローカルモデルにも差し替え可能（M3 以降） |
| 言語対応 | 拡張子ごとのハイライトと解析の設定で対応。最初は C++ だけ（M2 以降） |
| 音声認識 | ローカル（whisper.cpp）だけ（M4） |

## 3. 自作ライブラリと固定するコミット

4 つとも GitHub の LUDIARS 組織にある公開リポジトリです。2026-12-16 時点の main の先頭を固定候補にしています。

| ライブラリ | リポジトリ | 固定するコミット | Velox での役割 | M0 で使うか |
|---|---|---|---|---|
| Pictor | https://github.com/LUDIARS/Pictor | `1f73de513630b48ae032d7df409b7dd294171327` | 本文と UI の GPU 描画、グリフアトラス（`pictor/surface/vulkan_context.h`、`pictor/text/text_rasterizer.h`） | 使う |
| Lorica | https://github.com/LUDIARS/Lorica | `8ca65b83061d828f2b4cb044c50e0ba20214e64e` | 範囲検査（`Lorica::boundary`）、契約、`lorica_harden_target`、C++23 指定 | 使う |
| Tela | https://github.com/LUDIARS/Tela | `376a1ae144b49cbd709c9d7a3a9d53b56e5bf98f` | 本文以外の UI（コマンドパレット、設定など） | 固定だけ。リンクは M1 以降 |
| Canalis | https://github.com/LUDIARS/Canalis | `6e8bec6221c9af3b9f6004775855fc4e4cb721b5` | プロジェクト解析と AI 通信（C++ 版は `native/`） | 固定だけ。リンクは M3 以降 |

取り込み方で分かっていること:

- **Pictor:** README の組み込み方は `add_subdirectory` して `pictor` にリンクする形です。`PICTOR_BUILD_DEMO` と `PICTOR_BUILD_TESTS` は既定で ON なので、Velox からは OFF にしてください。Vulkan SDK が要り、GLFW が見つからなければ自分で取りに行きます。x86 では AVX2 を前提にしています。
- **Lorica:** `cmake_minimum_required(VERSION 3.24)`。`Lorica::boundary` はヘッダーだけ、`Lorica::contracts` は共有ライブラリです。
- **Tela:** Pictor 連携（`TELA_BUILD_GPU` など）は、Pictor を `find_library` で探す作りです。`add_subdirectory` した Pictor とどう繋ぐかは M1 で決めます。
- **Canalis:** `native/` は Lorica を別のコミット（`cab4f12086e30484f249d1b4aa479bf7cdec13a9`）で取りに行きます。親が先に同じ名前 `lorica` で `FetchContent_Declare` するか `Lorica::boundary` を作っていれば、そちらを使います。Velox 全体で Lorica を 1 つにするため、Velox 側で先に Lorica を宣言してください。

**ライブラリ自体には手を入れないでください。** 直す必要があるもの（例: Canalis の SSE ストリーミング受信、Pictor の Win32 用サーフェス）が見つかったら、`docs/lib-requests.md` に「どのライブラリの、何が足りず、どう直したいか」を書いて報告してください。

## 4. 未決事項（K.M. が決めていないこと）

ここは自分で確定させず、M0 の作業に必要な範囲で仮の選択をして、PR に「仮に〇〇にした」と書いてください。

1. **取り込み方式:** CMake の `FetchContent`（`GIT_TAG` にコミットを指定）か、git サブモジュールか。どちらでもコミット固定の決定は満たせます。提案は `FetchContent`（Canalis と同じ流儀で、ローカルの clone を `-D<LIB>_SOURCE_DIR=` で差し替えられるようにする）。
2. **Win32 のサーフェス:** Pictor のサーフェス提供は GLFW・Android・iOS 用だけで、Win32 を直接使う提供はありません。Velox 側で Pictor のサーフェス提供インターフェースを実装する案が第一。無理なら M0 だけ GLFW を使い、その理由を書いてください。
3. **M0 で使うフォント:** 未定。Pictor の `fonts/` か、ライセンスが明確な等幅フォントを 1 つ使い、どれを使ったかを書いてください。
4. **Tracy の版:** 未定。版を固定して取り込み、どれにしたかを書いてください。
5. **CI をどこで回すか:** 未定。GitHub Actions のワークフローを置く場合も、Windows 実機計測は CI ではなく手元で行う前提にしてください。
6. **パッケージ管理:** 設計書は CMake と vcpkg です。M0 で vcpkg が要らなければ入れなくて構いません。

## 5. M0 の範囲

設計書「開発の進め方」の M0 です: mmap、疎な行インデックス、Pictor（Vulkan）での文字描画、Tracy。

作るもの:

1. **CMake の骨組み:** C++23、`lorica_use_iso_cxx23()`、全ターゲットに `lorica_harden_target`、4 ライブラリのコミット固定（未使用の Tela と Canalis は宣言だけでもよい）。
2. **ファイルのマップ:** Windows は `CreateFileMapping` と `MapViewOfFile`、Linux は `mmap`。読み取り専用。入口の範囲検査は Lorica の `byte_view` と `checked_size`。
3. **疎な行インデックス:** 64KB チャンクごとに改行数だけを持つ。数え上げはワーカースレッドで AVX2。終わるまでは平均行長から全行数を推定し、終わったら差し替える。チャンク内の行位置は表示するときに求める。
4. **最初の画面の描画:** 先頭（または指定位置）から 1 画面分の行を取り出し、Pictor の TextRasterizer とグリフアトラスで描いて Present する。
5. **「操作できる」状態:** M0 では編集はしません。スクロールとカーソル移動（矢印キー、PageUp/PageDown、マウスホイール）を受け付ける状態を「操作できる」とします。これは設計書が編集を M1 に置いていることからの読み取りです。
6. **計測:** Tracy の区間（open、mmap、文字コード判定、行分割、グリフ配置、描画コマンド提出、Present）。加えて、開く操作から最初の Present の呼び出しが戻るまでの時間を高精度タイマーで取り、ログに出す。
7. **テスト用ファイルの生成ツール:** 1MB、10MB、100MB（約 295 万行のコード風テキスト）、1 行が数十 MB の巨大行ファイル、Shift_JIS のファイル。生成は決まった乱数種で毎回同じ内容にする。
8. **単体テスト（CTest）:** 行インデックスの数え上げと推定、チャンク境界をまたぐ行、空ファイル、改行なしのファイル、CRLF。

M0 でやらないこと: 編集、ピースツリー、アンドゥ、IME、保存、ハイライト、検索、Tela、Canalis、AI、Markdown、音声。

## 6. M0 の完了条件

| 確認すること | 基準 |
|---|---|
| ビルド | Windows の MSVC 19.52 以上でビルドできる。Linux の Clang 18 以上でもビルドできる |
| 開く速さ | Windows 実機（NVMe SSD、4 コア以上）で、起動済みの Velox が 100MB のファイルを開いてから最初の Present まで 10ms 以内（OS キャッシュに載った状態。回数は 20 回を提案、中央値と最大値を出す） |
| 操作 | 開いた直後からスクロールとカーソル移動を受け付ける |
| 全行インデックス | 裏で完了し、推定値が確定値に差し替わる。100MB で OS キャッシュに載った状態の完了時間をログに出す |
| テスト | 上の単体テストが Windows と Linux で通る |
| 安全 | AddressSanitizer を有効にしたビルドで、テストと 100MB を開く操作が通る |

Windows 実機での計測ができない環境で作業している場合は、そう書いて、計測手順（コマンドと見るべきログ）を PR に残してください。計測は K.M. が行います。

## 7. 進め方の決まり

- 作業は `main` から切ったブランチで行い、PR で出してください。`main` に直接 push しないでください。PR のマージは K.M. が行います。
- UI スレッドでは、表示範囲に比例する処理だけを行う（ファイル全体に比例する処理は持ち込まない）。
- ファイル I/O とパースのエラーは、例外ではなく `std::expected` で返す（設計書「C++23 で使う機能」）。
- 外部への通信（AI など）は M0 では一切入れない。
- 秘密情報（API キーなど）をリポジトリに入れない。
- コメントとドキュメントは日本語で構いません。

## 8. 報告のしかた

PR の説明に次を書いてください。

1. **Before / After:** 作業前と作業後で、何ができるようになったか。
2. **計測結果:** 表で。環境（CPU、SSD、OS、コンパイラの版）、ファイルの大きさ、20 回の中央値と最大値、各区間の内訳。測れていないものは「未計測」と書く。
3. **仮に決めたこと:** 第 4 節の未決事項それぞれについて、何を選んだかと理由。
4. **ライブラリへの要望:** `docs/lib-requests.md` に書いたものの要約。
5. **確かめていないこと:** 動作を確認できなかった点。

設計書の内容と実装で食い違う点が出たら、設計書（`docs/design.md`）は書き換えずに、PR で指摘してください。
