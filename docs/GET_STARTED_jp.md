# TrussC をはじめよう

TrussC は openFrameworks にインスパイアされた軽量なクリエイティブコーディングフレームワークです。
C++20 + sokol で構築されており、シンプルに書けてクロスプラットフォームで動作します。

`.trussc-version` または `trusscli use` で、プロジェクトの TrussC バージョンを固定できます。詳しくは [BUILD_SYSTEM.md › Build with a project’s pinned TrussC version](guides/BUILD_SYSTEM.md#build-with-a-projects-pinned-trussc-version) をご覧ください。プロジェクトをクローンしたあとの `trusscli build` は、キャッシュにない TrussC や addon をダウンロードする前に確認します。スクリプトや CI では `trusscli build --yes` を使います。詳しくは [BUILD_SYSTEM.md › Build a cloned project and download missing sources](guides/BUILD_SYSTEM.md#build-a-cloned-project-and-download-missing-sources) をご覧ください。

---

## AI アシスタント

### AI に、動いているアプリを見てもらう・操作してもらう

アプリを `trusscli run --mcp` で起動して、お使いの AI ツールをつなぎます。すると AI が、アプリを動かしたまま、スクリーンショットを撮ったり、クリックやキー入力をしたり、ノードツリーを見たり、tcxImGui の値を変えたりできます。AI が自分の書いたコードの結果を、自分で確かめられます。

```bash
TRUSSC_MCP_PORT=8080 trusscli run --mcp
claude mcp add --transport http my-app http://127.0.0.1:8080/mcp
```

2 行目は Claude Code の場合です。Streamable HTTP に対応した MCP クライアントなら、同じアドレスでつなげます。AI ができることの一覧と、配布するアプリで安全に使う方法は [AI_AUTOMATION.md](guides/AI_AUTOMATION.md)（英語）を参照してください。

### TrussC Assistant（Gemini）

<p align="center">
  <a href="https://gemini.google.com/gem/16aq3ccVPl33j6xSMyE7MWXDjaZvauL0I">
    <img src="images/TrussC_assistant.png" width="400" alt="TrussC Assistant">
  </a>
</p>

**[TrussC Assistant](https://gemini.google.com/gem/16aq3ccVPl33j6xSMyE7MWXDjaZvauL0I)** - TrussC を熟知した Gemini ベースの AI。API の質問、コード例の取得、トラブルシューティングに対応します。

### 自分の AI でドキュメント検索（MCP、ベータ版）

TrussC のドキュメント検索サーバーを、お使いの AI ツールにつなげます。
つなぐと、API の名前がわからなくても、ざっくりした質問から AI が該当するドキュメントを探せます。

- URL：`https://api.trussc.org/mcp`（Streamable HTTP）
- Claude Code：`claude mcp add --transport http --scope user trussc-docs https://api.trussc.org/mcp`
- claude.ai：上の URL をカスタムコネクタとして追加します。
- その他の AI ツール：Streamable HTTP に対応した MCP クライアントなら、この URL で使えます。

API の名前だけでなく、作りたいものやしたいことを、そのまま質問しても大丈夫です。

ベータ版のため、混雑時は遅くなったり使えなかったりすることがあります。

検索の改善のため、質問を記録し、半年ほど保存したあと削除します。IP アドレスは salt 付きのハッシュでだけ保存し、そのままの形では残しません。通信は Cloudflare を経由してサーバーに届くため、Cloudflare は IP アドレスを含む通信を中継します。検索の質問は、関連するドキュメントを選ぶために Jev（typesafe.ai）へ送られます。IP アドレスは送られません。trussc.org のチャットでは、回答も記録し、会話は Anthropic（Claude）でも処理されます。個人情報、パスワードなどの秘密の情報、非公開のコードは含めないでください。

---

## 1. 開発環境のセットアップ

### 必要なもの

| OS | コンパイラ |
|----|----------|
| macOS 14+ (Sonoma) | Xcode Command Line Tools (`xcode-select --install`) |
| iOS 16.4+ | macOS 上の Xcode（iOS SDK） |
| Windows | Visual Studio 2022 |
| Linux | GCC 10+ または Clang 10+ |

iOS の最低バージョンは、Metal の BC テクスチャ対応を判定できる 16.4 です。浮動小数点の `std::format` も使えます。
既存の iOS プロジェクトには `trusscli update` でこのデプロイメントターゲットを適用できます。

**CMake** も必要です。インストールしてください（入れない場合、ビルドが通らないことがあります）:
```bash
# macOS
brew install cmake

# Windows
winget install Kitware.CMake

# Linux
sudo apt install cmake
```

> **Windows での補足:** Visual Studio を「C++ によるデスクトップ開発」ワークロード
> （「C++ CMake tools」コンポーネントを含む）でインストールしている場合、TrussC は
> Visual Studio 同梱の CMake を自動的に見つけるため、上記の `winget` を入れなくても
> ビルドが通ることがあります。とはいえ確実なフォールバックとして入れておくことを推奨
> します。どの CMake が検出されているかは `trusscli doctor` で確認できます。

### Linux の依存パッケージ

Linux では追加の開発パッケージが必要です。ヘルパースクリプトでチェック＆インストールできます:

```bash
./tools/install_dependencies_linux.sh
```

不足パッケージを一覧表示し、インストールするか確認します。`-y` でプロンプトをスキップ:

```bash
./tools/install_dependencies_linux.sh -y
```

> **注意:** ビルドスクリプト（`tools/build_linux.sh`）実行時にも自動でこのチェックが走ります。

Linux の JPEG デコードには、システムの **libjpeg-turbo** (`pkg-config libjpeg`) が必要です。
インストーラーは `libjpeg-dev`（Ubuntu: `libjpeg-turbo8-dev`、Debian/Pi OS: `libjpeg62-turbo-dev`）も含みます。
手動で入れる場合:

```bash
sudo apt install libjpeg-dev
```

パッケージがない場合や `JCS_EXT_RGBA` がない場合は configure が失敗します。
Linux の JPEG に stb フォールバックはありません。他の画像形式・プラットフォームは stb_image を使います。

### エディタのセットアップ

入れる拡張機能はどのエディタでも共通です。エディタによって変わるのは IntelliSense だけです。

| 拡張機能 | 用途 | 対象 |
|-----------|---------|------|
| **CMake Tools** | ビルド連携 | すべてのエディタ |
| **CodeLLDB** | デバッグ | すべてのエディタ |
| **C/C++**（Microsoft） | IntelliSense（Windows ではデバッグも） | VSCode のみ |
| **clangd** | IntelliSense | VS Code のフォーク（Cursor、Antigravity、VSCodium、Windsurf など） |

- **VS Code のフォーク**では Microsoft の C/C++ 拡張が動きません（公式の VS Code 以外では起動を拒否します）。そのため clangd を使います。
- VSCode では C/C++ 拡張と clangd を一緒に入れないでください。IntelliSense がぶつかります。
- Windows + VSCode でも CodeLLDB を入れて問題ありません。生成される `launch.json` は Windows では C/C++ 拡張のデバッガ（`cppvsdbg`）を使うので、CodeLLDB は使われないだけです。
- **Windows + VS Code のフォーク**では `cppvsdbg` が使えません。プロジェクトを `--ide cursor` で生成してください（例: `trusscli update --ide cursor`）。この `launch.json` はどの OS でも CodeLLDB を使います。制限として、LLDB は MSVC ビルドを PDB 経由でデバッグするため、変数の表示や式の評価は Visual Studio のデバッガより弱くなります。
- プロジェクトは IDE を覚えています。その後の `trusscli update`、`trusscli addon add`、`trusscli addon remove` は `--ide cursor`（と `--web` / `--android` / `--ios` のターゲット）を付け直さなくても保ちます。保存先はプロジェクトの `CMakePresets.json` で、マシンごとのファイル（gitignore 対象）なので、clone し直すと `vscode` からになります。戻すときは `trusscli update --ide vscode` です。

---

## 2. trusscli のビルド

プロジェクト作成ツールをビルドします（初回のみ）。

**macOS:** `tools/build_mac.command` をダブルクリック

**Windows:** `tools/build_win.bat` をダブルクリック

**Linux:** `./tools/build_linux.sh` を実行（依存パッケージは自動でチェック・インストール）

依存パッケージ導入済みの無人ビルドには `./tools/build_linux.sh --no-deps --jobs 2 --non-interactive --no-launch` を使います（macOS は `./tools/build_mac.command`、`--no-deps` は何もしません）。

---

## 3. プロジェクトの作成

<p align="center">
  <img src="images/projectGenerator_generate.png" width="500" alt="Project Generator">
</p>

1. **Project Name** にプロジェクト名を入力
2. **Location** に保存先を選択
3. **IDE** で `Cursor` または `VSCode` を選択
4. （オプション）**Web Build** にチェックで Emscripten ビルドスクリプトを生成
5. **Generate Project** をクリック

プロジェクト名・バイナリー名は ASCII 英数字と `_ . + -` 以外の文字を 1 文字ずつ `_` に置き換え（日本語の「日」も 1 文字として扱います）、予約名には `app_` を付けます。フォルダー名は変わりません。

### Web ビルド (WebGPU)

TrussC はブラウザ向けに、既定では **WebGPU** でビルドします。WebGL 2 のバックエンドも使えます（`TC_WEB_BACKEND=GLES3`。[BUILD_SYSTEM.md](guides/BUILD_SYSTEM.md)（英語）を参照）。Web 向けにビルドするには:

1. プロジェクト生成/更新時に **Web Build** にチェック
2. `build-web.command` (macOS) または `build-web.bat` (Windows) スクリプトが生成される
3. スクリプトを実行してビルドし、WebGPU 対応ブラウザで `bin/<プロジェクト名>.html` を開く

`trusscli run --web` は localhost で配信し、LAN から開くには `--host`、特定のアドレスだけで待ち受けるには `--host <addr>` を指定します。

**VSCode/Cursor:** "Build Web" タスクも追加されます。`Cmd+Shift+B` / `Ctrl+Shift+B` → "Build Web" で実行できます。

> **注意:** WebGPU には最新のブラウザ（Chrome 113+、Edge 113+、Safari 18+）が必要です。

---

## 4. ビルドと実行

1. **Open in IDE** をクリックしてプロジェクトを開く
2. `F7` でビルド（または `Cmd+Shift+B` / `Ctrl+Shift+B`）
3. `F5` で実行

以上です！

---

## 5. サンプルを実行する

`examples/` フォルダに多くのサンプルがあります。

```
examples/
├── graphics/      # 2D 描画
├── 3d/            # 3D 描画
├── sound/         # サウンド
├── network/       # ネットワーク
└── ...
```

サンプルも同じ方法で実行できます:
1. Project Generator で **Import** をクリック
2. サンプルフォルダを選択
3. **Open in IDE** → `F5`

---

## 6. 既存プロジェクトの更新

<p align="center">
  <img src="images/projectGenerator_update.png" width="500" alt="Project Generator - Update">
</p>

TrussC プロジェクトやサンプル（例: `examples/graphics/graphicsExample`）をクローンした場合、ビルド前に IDE プロジェクトファイルを生成する必要があります。

1. **Import** をクリックしてプロジェクトフォルダを選択
2. **Update Project** をクリックして CMakeLists.txt と IDE ファイルを生成
3. **Open in IDE** → ビルドして実行

以下の場合にも便利です:
- ソースファイルのみを含むリポジトリをクローンした場合
- アドオンを変更した後にプロジェクトファイルを再生成したい場合
- IDE を切り替えたい場合（例: VSCode → Cursor）

---

## 7. コードを書く

### tcApp.h

```cpp
#pragma once

#include "tcBaseApp.h"
using namespace tc;
using namespace std;

class tcApp : public App {
public:
    // ライフサイクル
    void setup() override;      // 起動時に1回呼ばれる
    void update() override;     // 毎フレーム呼ばれる（ロジック）
    void draw() override;       // 毎フレーム呼ばれる（描画）
    void exit() override;       // cleanup の前に呼ばれる

    // キーイベント
    void keyPressed(int key) override;
    void keyReleased(int key) override;

    // マウスイベント
    void mousePressed(Vec2 pos, int button) override;
    void mouseReleased(Vec2 pos, int button) override;
    void mouseMoved(Vec2 pos) override;
    void mouseDragged(Vec2 pos, int button) override;
    void mouseScrolled(Vec2 delta) override;

    // ウィンドウイベント
    void windowResized(int width, int height) override;

    // ファイルドロップ
    void filesDropped(const vector<fs::path>& files) override;
};
```

必要なメソッドだけをオーバーライドしてください。すべてのメソッドには空のデフォルト実装があります。

### tcApp.cpp

```cpp
#include "tcApp.h"

void tcApp::setup() {
    // 初期化
}

void tcApp::update() {
    // 毎フレーム呼ばれる
}

void tcApp::draw() {
    clear(0.12);  // 背景色（0.0〜1.0 のグレースケール）

    setColor(colors::white);
    drawCircle(getWidth()/2, getHeight()/2, 100);
}

void tcApp::keyPressed(int key) {
    if (key == 'f') toggleFullscreen();
}

void tcApp::mousePressed(Vec2 pos, int button) {
    // マウスクリックの処理（pos.x, pos.y で座標を取得）
}

// ... 必要に応じて他のオーバーライドを実装
```

---

## 8. アプリアイコン

`icon/` フォルダにアイコンファイルを配置します。PNG は 1024×1024 の正方形を使ってください。小さい PNG は macOS/iOS で 1024×1024 に拡大され、ぼやけます:

```
myProject/
├── icon/
│   ├── AppIcon.icns      ← macOS 用
│   ├── AppIcon.icon/     ← macOS 26 Tahoe 用 (Icon Composer で作成)
│   └── AppIcon.ico       ← Windows 用
├── src/
└── CMakeLists.txt
```

**macOS:**
- `.icns` - 従来のアイコン形式（古い macOS に必要）
- `.icon` - macOS 26 Tahoe 以降の新形式（Xcode の Icon Composer で作成、actool が必要）
- 両方配置すると、両方のバージョンに対応できます
- 上記形式が使えない場合、`.png` を構成時に `sips` + `iconutil` で変換します（フル Xcode は不要）。ツールがない場合や失敗時は警告を出し、TrussC の既定アイコンを使います。
- `icon/` が空なら、警告なしで既定アイコンを使います。

**iOS:** `.png` を構成時に `sips` で 1024×1024 にリサイズし、ビルド先に保存します。PNG がない場合は 1024×1024 の TrussC 既定アイコンを使います。`sips` がない場合や失敗時は警告を出し、既定アイコンを使います。

**Windows:**
- `.ico` - Windows アイコン形式。`icon/` 内のユーザーの `.ico` は PNG より優先されます。
- `.png` - 構成時に ImageMagick 7（`magick`）でビルド先の `<target>_icon.ico` に変換します。`icon/` 内には書き込みません。PNG の SHA-256 が変わらなければ変換結果を再利用し、PNG を編集すると再構成・再変換されます。正方形でない PNG には警告を出します。ImageMagick がない場合や変換失敗時は警告を出し、`default.ico` を使います。

**Linux:** glob 順で最初の `.png` をビルド時に実行ファイルへ埋め込み、すべての X11 ウィンドウ（XWayland を含む）に使います。PNG がなければ既定の TrussC アイコンを埋め込みます。PNG の編集・追加・削除で再構成されます。画像変換ツールは不要です。 1024 px を推奨します。それより大きい画像は、縦横比を保ち、長辺が 1024 px になるよう自動的に縮小します。


## 9. 展示・常設での運用

何日も何週間も無人で動かす場合（展示、サイネージなど）は、ビルドとは別にマシン側の設定が必要です。

- **Windows:** [INSTALLATION_WINDOWS.md](guides/INSTALLATION_WINDOWS.md)（英語）で次の設定を説明しています。
  - Smart App Control
  - 画面を消さない設定
  - Windows Update による再起動
  - ダイアログを出さずにクラッシュダンプを残す方法
  - 自動起動と再起動
- **Linux（Raspberry Pi などの SBC）:** 起動時の自動起動とモニタのスリープ対策は、[HEADLESS_LINUX.md](guides/HEADLESS_LINUX.md) を参照してください。

相手機器の電源が切れる構成では、`connectAsync()` の前に
`client.setConnectTimeout(5)` を設定します。既定では OS の TCP 接続期限
（Linux では約127秒）に任せるため、次の再試行まで約1分待つことがあります。
展示では IP アドレスで接続し、DNS を待たないようにします。
接続中の同じホスト・ポートへの `connectAsync()` は何もせず、`isConnecting()`
で進行中か確認できます。描画ループでは `sendAsync()` を使うと、相手が読まなく
なっても描画を止めずに送信できます。送信は既定で進捗なし60秒でタイムアウトし、
エラーを通知して切断します。

## 次のステップ

基本に慣れてきたら、応用的な使い方の例を [RECIPES_jp.md](RECIPES_jp.md) にまとめています：スマートフォンの操作パネル、CLI ツール、常駐アプリです。

困ったら、[DEBUGGING.md（英語）](guides/DEBUGGING.md) でログの確認、よくある症状への対処、クラッシュ箇所の調べ方を確認してください。
