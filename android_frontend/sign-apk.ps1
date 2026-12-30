<#
.SYNOPSIS
Signs a downloaded Track N Race release APK locally without invoking Gradle.
.EXAMPLE
.\android_frontend\sign-apk.ps1 1.8.0 -ApkPath "$HOME\Downloads\app-release-unsigned.apk"
.DESCRIPTION
Defaults to app-release-unsigned.apk in the current directory. Use a trusted
build. Requires Java and Android SDK Build-Tools 35 or newer. Configure
android_frontend\keystore.properties or TNR_KEYSTORE_FILE and TNR_KEY_ALIAS.
apksigner prompts for passwords. The input is never modified.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory, Position = 0)]
    [string]$VersionNumber,
    [Parameter(Position = 1)]
    [string]$ApkPath = 'app-release-unsigned.apk',
    [string]$SdkRoot
)
$ErrorActionPreference = 'Stop'
# A failed signature check is expected for the unsigned input.
$PSNativeCommandUseErrorActionPreference = $false

if ($VersionNumber -notmatch '^([0-9]+)\.([0-9]{1,2})\.([0-9]{1,2})\z') {
    throw 'Use major.minor.patch with minor and patch below 100.'
}
$versionCode = [long]$Matches[1] * 10000 + [int]$Matches[2] * 100 + [int]$Matches[3]
if ($versionCode -lt 1 -or $versionCode -gt 2100000000) { throw 'Invalid Android versionCode.' }

# SHA-256 of the signing certificate verified on both 1.7.0 and 1.7.1.
$releaseCertificate = '719df24ee6898efb22600e80a5efd269ef032795bbe6253e4ee43ec1cca8396a'
$releaseDir = Join-Path (Split-Path -Parent $PSScriptRoot) "release\$VersionNumber"
$fileName = 'Track-N-Race-Android.apk'
$outputApk = Join-Path $releaseDir $fileName
foreach ($path in $outputApk, "$outputApk.sha256") {
    if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite $path" }
}
if (-not (Test-Path -LiteralPath $ApkPath -PathType Leaf)) { throw "Missing unsigned APK: $ApkPath" }

$roots = if ($SdkRoot) { $SdkRoot } else {
    $env:ANDROID_SDK_ROOT
    $env:ANDROID_HOME
    Join-Path $env:LOCALAPPDATA 'Android\Sdk'
}
$tools = foreach ($root in $roots) {
    if (-not $root) { continue }
    Get-ChildItem -LiteralPath (Join-Path $root 'build-tools') -Directory -ErrorAction SilentlyContinue |
        Where-Object {
            $_.Name -match '^\d+\.\d+\.\d+$' -and [version]$_.Name -ge [version]'35.0.0' -and
            (Test-Path -LiteralPath (Join-Path $_.FullName 'apksigner.bat')) -and
            (Test-Path -LiteralPath (Join-Path $_.FullName 'zipalign.exe')) -and
            (Test-Path -LiteralPath (Join-Path $_.FullName 'aapt2.exe'))
        }
}
$buildTools = $tools | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $buildTools) { throw 'Install Android SDK Build-Tools 35+ or specify -SdkRoot.' }
$signer = Join-Path $buildTools.FullName 'apksigner.bat'
$align = Join-Path $buildTools.FullName 'zipalign.exe'
$aapt = Join-Path $buildTools.FullName 'aapt2.exe'

$properties = Join-Path $PSScriptRoot 'keystore.properties'
if (Test-Path -LiteralPath $properties) {
    $settings = @{}
    foreach ($line in Get-Content -LiteralPath $properties) {
        if ($line -match '^\s*(storeFile|keyAlias)\s*=\s*(.*?)\s*$') {
            $settings[$Matches[1]] = $Matches[2]
        }
    }
    $store = $settings.storeFile
    $aliasName = $settings.keyAlias
} else {
    $store = $env:TNR_KEYSTORE_FILE
    $aliasName = $env:TNR_KEY_ALIAS
}
if (-not $store -or -not $aliasName) {
    throw 'Configure keystore.properties or set TNR_KEYSTORE_FILE and TNR_KEY_ALIAS.'
}
if (-not [IO.Path]::IsPathRooted($store)) { $store = Join-Path $PSScriptRoot $store }
if (-not (Test-Path -LiteralPath $store -PathType Leaf)) { throw "Keystore not found: $store" }

# Stage on the destination volume so File.Move can publish without overwriting.
$work = Join-Path (Split-Path -Parent $releaseDir) ('.sign-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work -Force | Out-Null
try {
    $source = Join-Path $work 'input.apk'
    $aligned = Join-Path $work 'aligned.apk'
    $signed = Join-Path $work 'signed.apk'
    Copy-Item -LiteralPath $ApkPath -Destination $source
    $badging = & $aapt dump badging $source
    if ($LASTEXITCODE -ne 0) { throw 'Cannot read APK manifest.' }
    $package = @($badging | Where-Object { $_ -cmatch '^package: ' })
    if ($package.Count -ne 1 -or $package[0] -cnotmatch "^package: name='com\.nogoat\.tracknrace' versionCode='$versionCode' versionName='$([regex]::Escape($VersionNumber))'" -or
        $badging -match '^application-debuggable') {
        throw "Expected a non-debuggable com.nogoat.tracknrace $VersionNumber ($versionCode) APK."
    }
    & $signer verify $source *> $null
    if ($LASTEXITCODE -eq 0) { throw 'Input is already signed. Supply the unsigned release APK.' }

    & $align -P 16 4 $source $aligned
    if ($LASTEXITCODE -ne 0) { throw 'APK alignment failed.' }
    & $signer sign --ks $store --ks-key-alias $aliasName --out $signed $aligned
    if ($LASTEXITCODE -ne 0) { throw 'APK signing failed.' }
    & $align -c -P 16 4 $signed
    if ($LASTEXITCODE -ne 0) { throw 'Signed APK failed alignment verification.' }
    $certs = & $signer verify --print-certs $signed
    if ($LASTEXITCODE -ne 0) { throw 'APK signature verification failed.' }
    $digests = @($certs -match '^Signer #\d+ certificate SHA-256 digest:')
    if ($digests.Count -ne 1 -or $digests[0] -notmatch "^Signer #1 certificate SHA-256 digest: $releaseCertificate\s*$") {
        throw 'APK signer does not match the Track N Race release certificate.'
    }

    $hash = (Get-FileHash -LiteralPath $signed -Algorithm SHA256).Hash.ToLowerInvariant()
    Set-Content -LiteralPath "$signed.sha256" -Encoding Ascii -Value "$hash  $fileName"
    New-Item -ItemType Directory -Path $releaseDir -Force | Out-Null
    [IO.File]::Move("$signed.sha256", "$outputApk.sha256")
    try { [IO.File]::Move($signed, $outputApk) }
    catch {
        Remove-Item -LiteralPath "$outputApk.sha256"
        throw
    }
    Write-Host "Verified $outputApk"
    Write-Host "APK SHA-256: $hash"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force
}
