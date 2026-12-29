# ロキと、キス Quest

Meta Quest 3向けの別アプリです。Rokid Glasses版の「ロキと、キス」とはパッケージも操作も分けています。

Questでは空間の中にロキが立ち、頭の位置と向きに合わせて見え方が変わります。待機中は全身、キスの寄りでは顔の表情を出します。操作はコントローラーのポインターです。台詞は、あらかじめ作ったロキの音声ファイルを再生します。音声操作は任意で、Questの日本語音声認識を使います。グラス版のつる操作とRokid音声は、このアプリでは使いません。パススルーの部屋の中に置き、キス中は吐息とあえぎが入ります。

パッケージ名は `jp.codex.lokikissquest` です。グラス版 `jp.codex.lokikisslight` には入れません。

## インストール

[Releases](https://github.com/tenru-do/loki-kiss-quest/releases) の `loki-kiss-quest.apk` を使います。

1. Quest 3で開発者モードとUSBデバッグを有効にして、ADBで接続します。
2. `adb install -r loki-kiss-quest.apk`
3. ライブラリの「ロキと、キス Quest」を開きます。

配布用APKには、開発PCで生成した `assets/voice/*.wav` を同梱します。利用者側で音声モデルやMuseのトークンは不要です。

## ビルド

JDK、Android SDK Platform 36、Android SDK Build-Tools 35.0.0を用意します。

```
.\build.ps1 -SdkRoot <SDKのパス> -JavaHome <JDKのパス>
```

`build/loki-kiss-quest.apk` ができます。
