param(
    [string]$MakeNsisPath = "",
    [string]$QtPrefix = $(if ($env:QT_PREFIX) { $env:QT_PREFIX } else { "C:\Qt\6.11.1\msvc2022_64" }),
    [string]$BreezePrefix = "",
    [string]$BreezeRuntimeDir = "C:\vcpkg\installed\x64-windows\bin"
)

$ErrorActionPreference = "Stop"

function Resolve-MakeNsis {
    param([string]$ExplicitPath)

    if ($ExplicitPath) {
        if (-not (Test-Path -LiteralPath $ExplicitPath -PathType Leaf)) {
            throw "makensis.exe was not found at: $ExplicitPath"
        }
        return [System.IO.Path]::GetFullPath($ExplicitPath)
    }

    $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }

    $candidates = @(
        (Join-Path ${env:ProgramFiles(x86)} "NSIS\makensis.exe"),
        (Join-Path $env:ProgramFiles "NSIS\makensis.exe")
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }

    if ($env:LOCALAPPDATA) {
        $cacheRoot = Join-Path $env:LOCALAPPDATA "electron-builder\Cache\nsis"
        $cached = Get-ChildItem -LiteralPath $cacheRoot -Filter makensis.exe -File -Recurse `
            -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($cached) { return $cached.FullName }
    }

    throw "NSIS was not found. Install NSIS or pass -MakeNsisPath."
}

# installer.nsi ships this list and its uninstaller deletes only these paths.
# Files come first, then folders (ending in \) deepest first. UTF-16LE without
# a BOM, for FileReadUTF16LE.
function Write-InstalledFileList {
    param([string]$SourceDir, [string]$Path)

    $root = [System.IO.Path]::GetFullPath($SourceDir).TrimEnd('\') + '\'
    $items = Get-ChildItem -LiteralPath $root -Recurse -Force
    $files = @($items | Where-Object { -not $_.PSIsContainer } |
        ForEach-Object { $_.FullName.Substring($root.Length) })
    $folders = @($items | Where-Object { $_.PSIsContainer } |
        ForEach-Object { $_.FullName.Substring($root.Length) + '\' } |
        Sort-Object { ($_ -split '\\').Count } -Descending)
    $text = (($files + $folders) | ForEach-Object { "$_`r`n" }) -join ''
    [System.IO.File]::WriteAllText($Path, $text, (New-Object System.Text.UnicodeEncoding($false, $false)))
}

$buildArgs = @{
    QtPrefix = $QtPrefix
    BreezeRuntimeDir = $BreezeRuntimeDir
}
if ($BreezePrefix) { $buildArgs.BreezePrefix = $BreezePrefix }

& "$PSScriptRoot\build.ps1" -WithBreeze @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$sourceDir = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "build\Release"))
$distDir = Join-Path $PSScriptRoot "dist"
$outputFile = [System.IO.Path]::GetFullPath(
    (Join-Path $distDir "Track-N-Race - Qt - Installer.exe"))
New-Item -ItemType Directory -Path $distDir -Force | Out-Null

$makeNsis = Resolve-MakeNsis $MakeNsisPath
$installedFiles = [System.IO.Path]::GetTempFileName()
$nsisDefines = @("/DSOURCE_DIR=$sourceDir", "/DOUTPUT_FILE=$outputFile",
    "/DINSTALLED_FILES=$installedFiles")
if ($env:TNR_APP_VERSION) { $nsisDefines += "/DAPP_VERSION=$env:TNR_APP_VERSION" }
try {
    Write-InstalledFileList -SourceDir $sourceDir -Path $installedFiles
    & $makeNsis @nsisDefines "$PSScriptRoot\installer.nsi"
}
finally {
    Remove-Item -LiteralPath $installedFiles -ErrorAction SilentlyContinue
}
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Installer: $outputFile" -ForegroundColor Green
