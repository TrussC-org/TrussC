# Web ビルドのセットアップ

TrussC の同じソースコードを Emscripten で WebAssembly にビルドし、ブラウザーで実行できます。
SDK を事前にインストールする必要はありません。描画には WebGPU または WebGL を使います。

## Hub からビルドする

プロジェクトを開き、レンチメニューで **WEB** を有効にします。Web ターゲットの表示は SDK の有無で変わりません。
**RUN Web (WebGPU)**（WebGL を選んだ場合は **RUN Web (WebGL)**）を押すとビルドを開始します。
SDK が見つからない場合は、ダウンロード容量、インストール後の概算容量（約 2 GB）、保存先を示す確認ダイアログが開きます。
**Download** を選ぶと進行状況を表示し、インストール後にビルドを続けます。
**Cancel**、またはダウンロード中の **STOP** で中止すると通常の画面に戻ります。
WEB を有効にしただけではダウンロードの確認を行いません。
ビルド後は表示された localhost の URL をブラウザーで開きます。**STOP** でサーバーを停止します。

## ターミナルからビルドする

```bash
trusscli update --web
trusscli build --web
trusscli run --web
```

初回のビルドで SDK がない場合は、容量と保存先を確認してダウンロードを承認します。
自動実行では `trusscli build --web --yes` で承認できます。
Linux では `python3` が `PATH` に必要です。macOS と Windows では SDK に同梱された Python を使います。
SDK のインストールや選択を行う C++ API はありません。

## API の Web 対応を確認する

`TC_PLATFORMS` は API の対応プラットフォーム、`TC_BACKENDS` は対応描画バックエンドを示します。
アプリから呼ぶ API の一覧に `web`、または選択した WebGPU/WebGL2 が含まれない場合、Web ビルドで
呼び出し位置に警告が出ます。注釈はリファレンスのバッジにも使います。ネイティブビルドではこの警告は出ません。
警告文は次のとおりです（一覧部分は宣言の文字列になります）。

```text
not available on Web (works on: macos, windows, linux)
not available with the WebGPU backend (works with: metal, d3d11, opengl, gles, vulkan, webgl2)
not available with the WebGL2 backend (works with: metal, d3d11, opengl, gles, vulkan, webgpu)
not available on Web without pthreads (works on: macos, windows, linux, android, ios)
```

任意のヒントは閉じ括弧の後に付きます。pthread を使わない Web ビルドではスレッド API に警告が出ます。
`tcApp::setup()` の中でネイティブ専用の呼び出しをガードし、ブラウザーでは対応する処理を選びます。

```cpp
#ifndef __EMSCRIPTEN__
tc::setWindowDecorated(false);
#endif
```

`trusscli build --web` は最後に、アプリの警告を重複のない **Web API warnings** 一覧として再表示します。
ファイル、行、列、API 名、警告文を示し、コンパイラの元の警告も残します。
ネイティブアプリや Web 出力をビルド・リンクせずに確認するには、次を実行します。

```bash
trusscli build --check-web
```

プロジェクトの `web` プリセットを `build-web/` に構成し、シェーダーヘッダーを生成してから、`compile_commands.json` のコンパイラで
アプリ自身のソースだけに `-fsyntax-only` を実行します。include、define、アドオン、保存済み Web
バックエンド、`__EMSCRIPTEN__` の分岐は Web ビルドと同じです。SDK の選択とインストール承認も
`--web` と共通です。先に上記の `trusscli update --web` で Web ターゲットを有効にします。
最後に同じ警告一覧を表示し、該当がなければ `No Web-unavailable API is used.` と表示します。
構文確認が成功すれば警告があっても終了コードは 0、コンパイルエラーは表示して非 0 を返します。
`--check-web` は単独で使います。`--web`、`--android`、`--ios` との併用はエラーです。
これらは CLI の設定で、確認を実行する C++ API はありません。

## 保存先と既存の SDK

SDK は `~/.trussc/emsdk/<version>` に共有保存します。Windows では `%USERPROFILE%/.trussc/emsdk/<version>` です。
`TRUSSC_CACHE_DIR` で `.trussc` に相当するキャッシュ root を変更できます。別のディスクへの symlink も使えます。
環境による選択を優先します。有効な `EMSDK`、`PATH` 上の `emcc` から見つかる SDK、明示的に設定した `TRUSSC_CACHE_DIR` 内のインストール完了済みの固定版 SDK の順です。
どれも SDK を選択しない場合は、`build-web/CMakeCache.txt` に記録された既存の toolchain を使い続けます。キャッシュに記録がなければ、保存済みプリセット内の既存の toolchain を使います。保存済みプリセットや既定のホームキャッシュだけでは、設定済みのプロジェクトの SDK を切り替えません。
記録された toolchain が存在しない場合は、通常どおり `EMSDK`、`PATH`、共有キャッシュの順に探し、必要ならダウンロードの承認を求めます。空または未完了のキャッシュ root は SDK を選択しません。`TRUSSC_CACHE_DIR` の値が空文字列の場合はエラーになります。
解決した toolchain のパスが異なる場合は、理由を表示してプロジェクトと共有 core の両方を切り替え、core を再ビルドします（小型のノート PC では約 5〜7 分）。異なる SDK を選択する環境を行き来すると、そのたびにこの時間がかかります。環境を変えずに再実行した場合は差分ビルドを維持します。symlink 経由で同じパスを指す場合は切り替えません。
SDK の選択を行う C++ API はありません。使いたい SDK を有効にするか `TRUSSC_CACHE_DIR` を設定してから、通常どおりビルドします（`--check-web` も同じ選択規則です）。

```bash
trusscli build --web
```

共有キャッシュを使う場合は `emsdk_env` の実行は不要です。

特定のバージョン、または未使用のキャッシュを削除できます。

```bash
trusscli cache remove --emsdk <version>
trusscli cache autoremove
```

描画バックエンド、手動の CMake ビルド、配信とブラウザーの対応は [Web Build](WEB_BUILD.md) をご覧ください。
