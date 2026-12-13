param(
    [string]$OutDir = (Join-Path $PSScriptRoot "out")
)

$ErrorActionPreference = "Stop"

$LibDir = Join-Path $OutDir "libs"
$ClassesDir = Join-Path $OutDir "classes"
New-Item -ItemType Directory -Force -Path $LibDir, $ClassesDir | Out-Null

$JackcessVer = "4.0.8"
$Lang3Ver = "3.17.0"
$LoggingVer = "1.3.4"

function Get-MavenJar($GroupPath, $Artifact, $Ver) {
    $JarName = "$Artifact-$Ver.jar"
    $Dst = Join-Path $LibDir $JarName
    if (-not (Test-Path $Dst) -or ((Get-Item $Dst).Length -eq 0)) {
        $Url = "https://repo1.maven.org/maven2/$GroupPath/$Artifact/$Ver/$JarName"
        Write-Host "Downloading $JarName..."
        Invoke-WebRequest -Uri $Url -OutFile $Dst -UseBasicParsing
    }
    return $Dst
}

$Jar1 = Get-MavenJar "com/healthmarketscience/jackcess" "jackcess" $JackcessVer
$Jar2 = Get-MavenJar "org/apache/commons" "commons-lang3" $Lang3Ver
$Jar3 = Get-MavenJar "commons-logging" "commons-logging" $LoggingVer
$Cp = "$Jar1;$Jar2;$Jar3"

$SrcFile = Join-Path $PSScriptRoot "src\EapxWriter.java"
Write-Host "Compiling EapxWriter.java..."
& javac --release 17 -encoding UTF-8 -cp $Cp -d $ClassesDir $SrcFile
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$MetaDst = Join-Path $ClassesDir "META-INF\native-image"
New-Item -ItemType Directory -Force -Path $MetaDst | Out-Null
Copy-Item (Join-Path $PSScriptRoot "src\META-INF\native-image\reflect-config.json") $MetaDst -Force
Copy-Item (Join-Path $PSScriptRoot "src\META-INF\native-image\resource-config.json") $MetaDst -Force

$AppJar = Join-Path $OutDir "eapx-writer.jar"
& jar --create --file $AppJar --main-class EapxWriter -C $ClassesDir .
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$NativeImage = Get-Command native-image -ErrorAction SilentlyContinue
if ($NativeImage) {
    $BinOut = Join-Path $OutDir "eapx-writer"
    Write-Host "Building standalone native Windows binary via GraalVM native-image -> $BinOut.exe"
    & native-image `
        --no-fallback `
        -O2 `
        -H:+AddAllCharsets `
        "-H:IncludeResources=com/healthmarketscience/jackcess/.*" `
        "-Dorg.apache.commons.logging.Log=org.apache.commons.logging.impl.NoOpLog" `
        -cp "$AppJar;$Cp" `
        EapxWriter `
        -o $BinOut
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & "$BinOut.exe" --version
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & "$BinOut.exe" --self-test
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} else {
    Write-Host "native-image not found; testing JAR fallback..."
    & java -cp "$AppJar;$Cp" EapxWriter --version
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & java -cp "$AppJar;$Cp" EapxWriter --self-test
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
