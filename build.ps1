param(
    [Parameter(Mandatory)][string]$SdkRoot,
    [Parameter(Mandatory)][string]$JavaHome
)
$ErrorActionPreference = 'Stop'
$SdkRoot = (Resolve-Path -LiteralPath $SdkRoot).Path
$JavaHome = (Resolve-Path -LiteralPath $JavaHome).Path
$env:JAVA_HOME = $JavaHome
$tools = Join-Path $SdkRoot 'build-tools/35.0.0'
$android = Join-Path $SdkRoot 'platforms/android-36/android.jar'

function Invoke-BuildTool([string]$Command, [string[]]$Arguments) {
    & $Command @Arguments
    if ($LASTEXITCODE) { throw "$Command exited with code $LASTEXITCODE" }
}

Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force build/classes,build/dex | Out-Null
    if (Test-Path -LiteralPath 'build/compiled.zip') { Remove-Item -LiteralPath 'build/compiled.zip' -Force }
    $sources = @(
        'Encounter.java',
        'LineVoice.java',
        'QuestListen.java',
        'XrBridge.java',
        'FaceRig.java',
        'FaceDirector.java',
        'GpuFrame.java',
        'FullBody.java',
        'BodyMotion.java'
    )
    Invoke-BuildTool "$JavaHome/bin/javac.exe" (@('--release','8','-encoding','UTF-8','-cp',$android,'-d','build/classes') + $sources)
    $classes = @(Get-ChildItem build/classes -Recurse -Filter '*.class' | ForEach-Object FullName)
    Invoke-BuildTool "$tools/d8.bat" (@('--min-api','28','--lib',$android,'--output','build/dex') + $classes)
    Invoke-BuildTool "$tools/aapt2.exe" @('compile','--dir','res','-o','build/compiled.zip')
    Invoke-BuildTool "$tools/aapt2.exe" @('link','-I',$android,'--manifest','AndroidManifest.xml','-A','assets','-o','build/base.apk','build/compiled.zip')
    Invoke-BuildTool "$JavaHome/bin/jar.exe" @('uf','build/base.apk','-C','build/dex','classes.dex')
    $ndkRoot = Get-ChildItem -LiteralPath (Join-Path $SdkRoot 'ndk') -Directory | Sort-Object Name -Descending | Select-Object -First 1
    if (!$ndkRoot) { throw "Android NDK not found under $SdkRoot\ndk" }
    $clang = Join-Path $ndkRoot.FullName 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe'
    if (!(Test-Path -LiteralPath $clang)) { throw "NDK clang++ not found: $clang" }
    $include = (Resolve-Path -LiteralPath 'third_party/loader/prefab/modules/headers/include').Path
    $loaderSo = (Resolve-Path -LiteralPath 'third_party/loader/jni/arm64-v8a/libopenxr_loader.so').Path
    $libDir = Join-Path $PSScriptRoot 'build/lib/arm64-v8a'
    New-Item -ItemType Directory -Force -Path $libDir | Out-Null
    $nativeOut = Join-Path $libDir 'libloki_xr.so'
    & $clang --target=aarch64-linux-android28 -fPIC -shared -O2 -std=c++17 -static-libstdc++ `
        "-I$include" 'native/loki_xr.cpp' `
        -landroid -llog -lEGL -lGLESv3 -ljnigraphics `
        $loaderSo `
        -o $nativeOut
    if ($LASTEXITCODE) { throw "native build exited with code $LASTEXITCODE" }
    Copy-Item -LiteralPath $loaderSo -Destination (Join-Path $libDir 'libopenxr_loader.so') -Force
    Invoke-BuildTool "$JavaHome/bin/jar.exe" @('uf','build/base.apk','-C','build','lib')
    Invoke-BuildTool "$tools/zipalign.exe" @('-f','-p','4','build/base.apk','build/aligned.apk')
    if (!(Test-Path -LiteralPath 'build/debug.keystore')) {
        Invoke-BuildTool "$JavaHome/bin/keytool.exe" @('-genkeypair','-storetype','PKCS12','-keystore','build/debug.keystore','-storepass','android','-alias','androiddebugkey','-keyalg','RSA','-keysize','2048','-validity','10000','-dname','CN=Android Debug')
    }
    Invoke-BuildTool "$tools/apksigner.bat" @('sign','--ks','build/debug.keystore','--ks-pass','pass:android','--v4-signing-enabled','false','--out','build/loki-kiss-quest.apk','build/aligned.apk')
    Invoke-BuildTool "$tools/apksigner.bat" @('verify','build/loki-kiss-quest.apk')
} finally {
    Pop-Location
}
