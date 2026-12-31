# TrussC をはじめよう

TrussC は openFrameworks にインスパイアされた軽量なクリエイティブコーディングフレームワークです。
C++20 + sokol で構築されており、シンプルに書けてクロスプラットフォームで動作します。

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

TrussC のドキュメント検索を、MCP で自分の AI ツールにつなげて質問できます。質問は検索の改善のために記録されます。個人情報や秘密の情報は含めないでください。

- URL：`https://api.trussc.org/mcp`（Streamable HTTP）
- Claude Code：`claude mcp add --transport http --scope user trussc-docs https://api.trussc.org/mcp`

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

iOS の最低バージョンは、Metal の BC テクスチャ対応を判定できる 16.4 です。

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

### Windows 11: スマート アプリ コントロール

スマート アプリ コントロール（Smart App Control）が有効だと、ビルドしたばかりの署名のないプログラム
（`trusscli.exe` や TrussC のサンプルを含む）が、ビルドに成功していても実行をブロックされることがあります。
ビルドしたアプリが起動しないときは、[INSTALLATION_WINDOWS.md › Smart App Control](guides/INSTALLATION_WINDOWS.md#1-smart-app-control-windows-11)（英語）をご覧ください。

### Linux の依存パッケージ

> **デスクトップのない Linux の場合:** Raspberry Pi OS Lite や Orange Pi など、コンソールだけの環境は [HEADLESS_LINUX.md](guides/HEADLESS_LINUX.md)（英語）をご覧ください。

Linux では追加の開発パッケージが必要です。ヘルパースクリプトでチェック＆インストールできます:

```bash
./tools/install_dependencies_linux.sh
```

不足パッケージを一覧表示し、インストールするか確認します。`-y` でプロンプトをスキップ:

```bash
./tools/install_dependencies_linux.sh -y
```

> **注意:** ビルドスクリプト（`tools/build_linux.sh`）実行時にも自動でこのチェックが走ります。

JPEG の読み込みに使う **libjpeg-turbo**（`libjpeg-dev`）もこのスクリプトが入れます。手動で入れる場合:

```bash
sudo apt install libjpeg-dev
```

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

## 2. TrussC Hub のビルド

TrussC Hub は、プロジェクトの作成・ビルド・実行を行うアプリです。
ビルドとは、ソースコードから実行できるアプリを作る作業のことです。最初に一度だけ、Hub 自体をビルドします。

**macOS:** `tools/build_mac.command` をダブルクリック（ビルドが終わると Hub が開きます）

**Windows:** `tools/build_win.bat` をダブルクリック

**Linux:** `./tools/build_linux.sh` を実行（依存パッケージは自動でインストールされます）

Build output lives in `tools/trusscli/bin/`: `TrussC Hub.app` and the `trusscli` symlink on macOS, `trusscli.exe` on Windows, and `trusscli` on Linux.

同じプログラムがターミナル用の `trusscli` コマンドにもなります。引数なしの `trusscli` は Hub を開きます。

---

## 3. プロジェクトの作成

<p align="center">
  <img src="images/hub/project.png" width="400" alt="TrussC Hub のプロジェクト画面">
</p>

1. **New project** をクリックし、名前を入力して保存先を選びます。
2. Hub が新しいプロジェクトを開きます。**Edit (VSCode)** を押すと、エディタでコードが開きます（ボタンの表記は、設定したエディタによって変わります）。

プロジェクト画面のレンチのアイコンから、エディタ、グラフィックスバックエンド、ビルドタイプ、追加のターゲット
（Web、Android、iOS）を設定できます。Hub の各画面の使い方は [TrussC_Hub.md（英語）](guides/TrussC_Hub.md) で説明しています。

### Web ビルド

TrussC のプロジェクトは、ブラウザで動く Web 版としてもビルドできます。Web ビルドは **WebGPU**（フォールバックとして WebGL）を使い、
初回の Web ビルドで Emscripten SDK が見つからない場合は、ダウンロードの確認後に自動でインストールします。手順は [Web ビルドのセットアップ](guides/WEB_BUILD_ja.md)をご覧ください。

---

## 4. ビルドと実行

**RUN** をクリックします。Hub がプロジェクトをビルドして起動し、Monitor 画面に切り替わります。
Monitor 画面には、実行中のアプリのメモリ使用量、フレームレート、ログが表示されます。**STOP** でアプリを終了します。

コードを変更したら、アプリを終了してもう一度 **RUN** を押します。変更した部分だけがリビルド（ビルドし直し）されて、アプリが起動します。

エディタからビルドすることもできます。`F7` でビルド（または `Cmd+Shift+B` / `Ctrl+Shift+B`）、`F5` でデバッガ付きで実行します。

> **ヒント:** アプリを終了してリビルドしなくても、プログラムを実行したままコードの変更を反映できる「ホットリロード」という機能があります。`tcApp.cpp` の `#include "tcApp.h"` の下に `TC_HOT_RELOAD(tcApp)` を追記すると有効になり、それ以降はソースを保存するたびに数秒で反映されます。詳しくは [Hot Reload](guides/BUILD_SYSTEM.md#8-hot-reload-development) をご覧ください。

### プロファイラで、負荷の重い処理を見つけ出す

<p align="center">
  <img src="images/hub/profiler-callstack.png" width="560" alt="TrussC Hub のプロファイラ">
</p>

アプリの動作が重いときは、プロファイラ（どの処理にどれだけ時間がかかっているかを計測するツール）で原因を探せます。
アプリの実行中に Monitor 画面の **PROFILER** タブを開き、**START** を押してください。数秒たつと、関数ごとの
1 フレームあたりの処理時間が表に並びます。行を展開すると、その関数が呼び出している関数をたどれます。
コードを変更する必要はありません。各ビューの見方は [TrussC_Hub.md › PROFILER](guides/TrussC_Hub.md#4-profiler--where-the-time-goes) で説明しています。MCP コマンド、単発キャプチャ、プラットフォームごとの注意点は [PROFILER.md](guides/PROFILER.md)（英語）を参照してください。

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

Hub で **Open project**（プロジェクト画面では **Choose**）をクリックしてサンプルのフォルダを選ぶか、サンプルのプロジェクトフォルダ
（例えば `examples/graphics/graphicsExample`）を Hub のウィンドウにドロップしてください。
**RUN** ボタンを押すと、ビルドのあとプログラムが実行されます。

---

## 6. git clone やダウンロードで入手したプロジェクトを開く

GitHub から `git clone` したプロジェクト、ZIP でダウンロードしたプロジェクト、他の人から受け取ったプロジェクトも、
サンプルと同じ手順で開けます。Hub で開いて **RUN** を押してください。

こうしたプロジェクトには、ビルドに必要なファイル（`CMakeLists.txt`、`CMakePresets.json`、エディタ用のファイル）が
入っていないことがあります。足りないファイルは Hub が自動で生成します。うまくビルドできないときは、レンチのメニューの
**Update project** で生成し直してください。ターミナルからは `trusscli update -p <フォルダ>` で同じことができます。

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

private:
    float x = 0;
};
```

必要なメソッドだけをオーバーライドしてください。すべてのメソッドには空のデフォルト実装があります。

### tcApp.cpp

```cpp
#include "tcApp.h"

void tcApp::setup() {
    x = getWidth() / 2;
}

void tcApp::update() {
    x += 2;
    if (x > getWidth()) {
        x = 0;
    }
}

void tcApp::draw() {
    clear(0.12);
    setColor(colors::white);
    drawCircle(x, getHeight() / 2, 50);
}

void tcApp::keyPressed(int key) {
    if (key == 'f') {
        toggleFullscreen();
    }
}

void tcApp::mousePressed(Vec2 pos, int button) {
    x = pos.x;
}

// ... 必要に応じて他のオーバーライドを実装
```

`setup()` で円を中央に置き、`update()` で毎フレーム 2 ピクセルずつ右へ動かして、右端を越えたら左端に戻します。`draw()` はその位置に円を描きます。クリックすると円がクリックした位置に移り、F キーでフルスクリーンを切り替えます。

---

## 8. アプリアイコン

`icon/` フォルダにアイコンファイルを置くと、アプリのアイコンになります。PNG は 1024×1024 の正方形を使ってください。

```
myProject/
├── icon/
│   ├── AppIcon.icns      ← macOS 用
│   ├── AppIcon.icon/     ← macOS 26 Tahoe 用 (Icon Composer で作成)
│   └── AppIcon.ico       ← Windows 用
├── src/
└── CMakeLists.txt
```

- **macOS:** `.icns`（従来の形式）と `.icon`（macOS 26 Tahoe 以降の形式、Xcode の Icon Composer で作成）。両方置けます。`.png` だけでも自動で変換されます。
- **Windows:** `.ico`。`.png` から自動で変換するには ImageMagick 7 が必要です。
- **Linux / iOS:** `.png` をそのまま使います。

`icon/` が空の場合は、TrussC の既定アイコンになります。変換の詳細は [BUILD_SYSTEM.md › App Icon](guides/BUILD_SYSTEM.md#app-icon)（英語）をご覧ください。

---

## 9. 展示・常設での運用

何日も何週間も無人で動かす場合（展示、サイネージなど）は、ビルドとは別にマシン側の設定が必要です。

- **Windows:** [INSTALLATION_WINDOWS.md](guides/INSTALLATION_WINDOWS.md)（英語）で次の設定を説明しています。
  - Smart App Control
  - 画面を消さない設定
  - Windows Update による再起動
  - ダイアログを出さずにクラッシュダンプを残す方法
  - 自動起動と再起動
- **Linux（Raspberry Pi などの SBC）:** 起動時の自動起動とモニタのスリープ対策は、[HEADLESS_LINUX.md](guides/HEADLESS_LINUX.md) を参照してください。

## 次のステップ

基本に慣れてきたら、応用的な使い方の例を [RECIPES_jp.md](RECIPES_jp.md) にまとめています：スマートフォンの操作パネル、CLI ツール、常駐アプリです。

プロジェクトごとに使う TrussC のバージョンを固定したいときは、[BUILD_SYSTEM.md › Build with a project’s pinned TrussC version](guides/BUILD_SYSTEM.md#build-with-a-projects-pinned-trussc-version)（英語）をご覧ください。

困ったら、[DEBUGGING.md（英語）](guides/DEBUGGING.md) でログの確認、よくある症状への対処、クラッシュ箇所の調べ方を確認してください。
