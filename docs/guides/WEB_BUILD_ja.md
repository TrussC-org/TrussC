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

## 保存先と既存の SDK

SDK は `~/.trussc/emsdk/<version>` に共有保存します。Windows では `%USERPROFILE%/.trussc/emsdk/<version>` です。
`TRUSSC_CACHE_DIR` で `.trussc` に相当するキャッシュ root を変更できます。別のディスクへの symlink も使えます。
設定済みのプロジェクトでは、`build-web/CMakeCache.txt` に記録された toolchain のファイルが存在する間は使い続けます。そこに記録がない場合は、保存済みプリセット内の既存の toolchain を使います。
それ以外の場合は `EMSDK`、次に `PATH` 上の `emcc`、最後に共有キャッシュの順で探します。
このプロジェクトを別の SDK に切り替えるには、切り替え先の SDK をシェルで有効にしてから、toolchain のパスをその SDK のものに置き換え、プロジェクトのディレクトリで次のコマンドを実行します。

```bash
cmake -E rm -rf build-web
cmake --preset web -DCMAKE_TOOLCHAIN_FILE="/path/to/another/emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake"
```

共有キャッシュを使う場合は `emsdk_env` の実行は不要です。

特定のバージョン、または未使用のキャッシュを削除できます。

```bash
trusscli cache remove --emsdk <version>
trusscli cache autoremove
```

描画バックエンド、手動の CMake ビルド、配信とブラウザーの対応は [Web Build](WEB_BUILD.md) をご覧ください。
