$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vs = & $vswhere -all -latest -products '*' -version '[18.0,19.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json
if (!$vs) {
    throw 'Visual Studio 2026 C++ tools were not found.'
}
$vs | Select-Object installationPath, installationVersion, isComplete, isLaunchable, isRebootRequired
[ordered]@{
    Windows = (Get-ItemProperty 'HKLM:/SOFTWARE/Microsoft/Updates' -ErrorAction SilentlyContinue).UpdateExeVolatile
    CBS = Test-Path 'HKLM:/SOFTWARE/Microsoft/Windows/CurrentVersion/Component Based Servicing/RebootPending'
    WindowsUpdate = Test-Path 'HKLM:/SOFTWARE/Microsoft/Windows/CurrentVersion/WindowsUpdate/Auto Update/RebootRequired'
    PendingFileRename = $null -ne (Get-ItemProperty 'HKLM:/SYSTEM/CurrentControlSet/Control/Session Manager' `
        -Name PendingFileRenameOperations -ErrorAction SilentlyContinue)
} | ConvertTo-Json

$toolset = Get-ChildItem "$($vs.installationPath)/VC/Tools/MSVC" -Directory |
    Where-Object { [version]$_.Name -ge [version]'14.51' -and (Test-Path "$($_.FullName)/bin/Hostx64/x64/cl.exe") } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (!$toolset) {
    throw 'MSVC 14.51 or newer is required.'
}
"VCVARSALL=$($vs.installationPath)\VC\Auxiliary\Build\vcvarsall.bat" >> $env:GITHUB_ENV
"MSVC_VERSION=$(([version]$toolset.Name).ToString(2))" >> $env:GITHUB_ENV
"MSVC_COMPILER=$($toolset.FullName)\bin\Hostx64\x64\cl.exe" >> $env:GITHUB_ENV

function Get-VerifiedArchive($url, $sha256) {
    $file = Join-Path $env:RUNNER_TEMP "downloads/$([IO.Path]::GetFileName($url))"
    if (!(Test-Path -LiteralPath $file)) {
        Invoke-WebRequest -Uri $url -OutFile $file -MaximumRetryCount 3
    }
    if ((Get-FileHash -LiteralPath $file).Hash -ne $sha256) {
        throw "Unexpected SHA-256 for $url."
    }
    return $file
}

New-Item -ItemType Directory -Force "$env:RUNNER_TEMP/downloads" | Out-Null
$ccache = Get-VerifiedArchive `
    'https://github.com/ccache/ccache/releases/download/v4.14.4/ccache-4.14.4-windows-x86_64.zip' `
    'e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e'
Expand-Archive -LiteralPath $ccache -DestinationPath "$env:RUNNER_TEMP/cache-tools"
(Get-ChildItem "$env:RUNNER_TEMP/cache-tools" -Filter ccache.exe -Recurse).DirectoryName >> $env:GITHUB_PATH

$repository = 'https://download.qt.io/online/qtsdkrepository/windows_x86/ifw/tools_ifw_411/qt.tools.ifw.411'
$ifw = Get-VerifiedArchive "$repository/4.11.1-0-202612021339ifw-win-x64.7z" `
    'f97a2911755d0d7022e12b1e87eafa130e4a22ab3bacbc49d47b314e89983b6f'
7z x $ifw "-o$env:RUNNER_TEMP/ifw" -y | Out-Host
$creator = Get-Item "$env:RUNNER_TEMP/ifw/bin/binarycreator.exe"
"BINARYCREATOR=$($creator.FullName)" >> $env:GITHUB_ENV
