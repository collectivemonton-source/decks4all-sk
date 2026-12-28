# Builds the MONOLITH APK on Windows with the Android Studio tools already installed.
# Usage: powershell -File platform\android\package-windows.ps1 -Key C:\path\debug.keystore [-Demo song.mp3] [-Abis arm64-v8a,x86_64]
param([string]$Key,[string]$KeyPass='monolith',[string]$Demo='',[string]$Abis='arm64-v8a,x86_64')
$ErrorActionPreference='Stop'; $env:JAVA_TOOL_OPTIONS=''
$root=(Resolve-Path "$PSScriptRoot\..\..").Path; $w="$root\build\android"; $sdk="$env:LOCALAPPDATA\Android\Sdk"
$ndk=(Get-ChildItem "$sdk\ndk" | Sort-Object Name | Select-Object -Last 1).FullName
$bt=(Get-ChildItem "$sdk\build-tools" | Sort-Object Name | Select-Object -Last 1).FullName
$jar=(Get-ChildItem "$sdk\platforms\*\android.jar" | Select-Object -Last 1).FullName
$cm=(Get-ChildItem "$sdk\cmake" | Sort-Object Name | Select-Object -Last 1).FullName+'\bin'
$env:JAVA_HOME='C:\Program Files\Android\Android Studio\jbr'; $env:PATH="$env:JAVA_HOME\bin;$env:PATH"
function Run($what,[scriptblock]$b){ Write-Output "== $what"; $ErrorActionPreference='Continue'; & $b 2>&1 | ForEach-Object { "$_" } | Select-Object -Last 25; if($LASTEXITCODE -ne 0){ throw "$what failed ($LASTEXITCODE)" }; $script:ErrorActionPreference='Stop' }
New-Item -ItemType Directory -Force $w | Out-Null
$sdl="$w\SDL2-2.32.10"
if(!(Test-Path $sdl)){
  $t="$w\sdl.tgz"; Invoke-WebRequest -UseBasicParsing 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz' -OutFile $t
  if((Get-FileHash $t).Hash -ne '5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165'){ throw 'SDL2 download does not match its checksum' }
  Run 'unpack SDL2' { tar -xzf $t -C $w }
}
$apk="$w\apk"; if(Test-Path $apk){ Remove-Item -Recurse -Force $apk }
New-Item -ItemType Directory -Force "$apk\assets\files","$apk\assets\web","$w\res\drawable","$w\java","$w\classes" | Out-Null
$mk=(Get-Content "$root\Makefile" -Raw).Replace("`r","")
$src=([regex]::Match($mk,'(?ms)^SRC = (.*?[^\\])\r?\n').Groups[1].Value -replace '\\\r?\n',' ').Trim() -split '\s+'
$bin="$ndk\toolchains\llvm\prebuilt\windows-x86_64\bin"
foreach($abi in $Abis.Split(',')){
  $d="$w\native-$abi"; $lib="$apk\lib\$abi"; New-Item -ItemType Directory -Force $lib | Out-Null
  Run "SDL2 configure $abi" { & "$cm\cmake.exe" -S $sdl -B $d -G Ninja "-DCMAKE_MAKE_PROGRAM=$cm\ninja.exe" "-DCMAKE_TOOLCHAIN_FILE=$ndk\build\cmake\android.toolchain.cmake" "-DANDROID_ABI=$abi" -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5 }
  Run "SDL2 build $abi" { & "$cm\cmake.exe" --build $d --target SDL2 -j 4 }
  Copy-Item "$d\libSDL2.so" $lib
  $tgt=@{'arm64-v8a'='aarch64-linux-android26';'armeabi-v7a'='armv7a-linux-androideabi26';'x86_64'='x86_64-linux-android26'}[$abi]
  Push-Location $root
  Run "MONOLITH $abi" { & "$bin\clang.exe" "--target=$tgt" -O3 -std=gnu11 -fPIC -shared -fno-math-errno -w -Ithird_party/clap/include '-Wl,--no-undefined,-z,max-page-size=16384' "-I$d\include-config-release\SDL2" "-I$d\include" "-I$d\include\SDL2" @src "-L$lib" -lSDL2 -llog -landroid -lm -o "$lib\libmain.so" }
  Pop-Location
  Run "strip $abi" { & "$bin\llvm-strip.exe" --strip-unneeded "$lib\libmain.so" "$lib\libSDL2.so" }
}
Remove-Item "$w\res\drawable\*"; Copy-Item "$PSScriptRoot\res\drawable\*" "$w\res\drawable"
Copy-Item -Recurse "$root\kits" "$apk\assets\files\kits"; Copy-Item -Recurse "$PSScriptRoot\files\*" "$apk\assets\files"
Copy-Item "$PSScriptRoot\worlds\web\*" "$apk\assets\web"
Copy-Item "$root\THIRD_PARTY.md","$root\LICENSE","$root\assets\OFL.txt","$root\cross\LICENSE-SDL2.txt","$PSScriptRoot\monolith-splash.png" "$apk\assets"
if($Demo){ New-Item -ItemType Directory -Force "$apk\assets\music" | Out-Null; Copy-Item $Demo "$apk\assets\web\beat.mp3"; Copy-Item $Demo "$apk\assets\music\MNLTH_MAQUINA_ROTA_001_130_Am.mp3" }
Run 'resources' { & "$bt\aapt2.exe" compile --dir "$w\res" -o "$w\res.zip" }
Run 'manifest' { & "$bt\aapt2.exe" link -I $jar --manifest "$PSScriptRoot\AndroidManifest.xml" -o "$w\base.apk" "$w\res.zip" }
Copy-Item "$sdl\android-project\app\src\main\java\org\libsdl\app\*.java" "$w\java"
$h="$w\java\HIDDeviceManager.java"; $x=[IO.File]::ReadAllText($h)
$x=$x.Replace('mContext.registerReceiver(mUsbBroadcast, filter);','if (android.os.Build.VERSION.SDK_INT >= 33) mContext.registerReceiver(mUsbBroadcast, filter, android.content.Context.RECEIVER_NOT_EXPORTED); else mContext.registerReceiver(mUsbBroadcast, filter);')
[IO.File]::WriteAllText($h,$x)
$j=@(Get-ChildItem "$w\java\*.java" | ForEach-Object FullName)+"$PSScriptRoot\Player.java"+"$PSScriptRoot\worlds\MainActivity.java"
Run 'java' { javac -nowarn -encoding UTF-8 --release 8 -classpath $jar -d "$w\classes" @j }
Run 'jar' { jar cf "$w\app.jar" -C "$w\classes" . }
Run 'dex' { & "$bt\d8.bat" --min-api 26 --lib $jar --output $apk "$w\app.jar" }
Run 'pack' { jar uf0M "$w\base.apk" -C $apk . }
$v=[regex]::Match((Get-Content "$PSScriptRoot\AndroidManifest.xml" -Raw),'versionName="([^"]+)"').Groups[1].Value
$out="$root\dist\MONOLITH-android-$v.apk"; New-Item -ItemType Directory -Force "$root\dist" | Out-Null
Run 'align' { & "$bt\zipalign.exe" -P 16 -f 4 "$w\base.apk" "$w\aligned.apk" }
Run 'sign' { & "$bt\apksigner.bat" sign --ks $Key --ks-pass "pass:$KeyPass" --out $out "$w\aligned.apk" }
Run 'badging' { & "$bt\aapt2.exe" dump badging $out | Select-String 'package:|launchable|native-code' }
Run 'verify' { & "$bt\apksigner.bat" verify $out }
Write-Output "APK $out $((Get-Item $out).Length) bytes"
