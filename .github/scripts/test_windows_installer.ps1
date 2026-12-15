$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or !$env:RUNNER_TEMP) {
    throw 'The installation test requires an ephemeral GitHub-hosted runner.'
}

$version = (Select-String '^CMAKE_PROJECT_VERSION:STATIC=(.+)$' build/CMakeCache.txt).Matches.Groups[1].Value
$installer = Get-Item "build/briefutil_v${version}_windows_x64_unsigned.exe"
if ((Get-AuthenticodeSignature -FilePath $installer.FullName).Status -ne 'NotSigned') {
    throw 'Expected an unsigned installer.'
}
$renderer = git -C build/_deps/mark2haru-src rev-parse HEAD
if ($renderer -ne (git -C build/_deps/mark2haru-src rev-parse origin/master)) {
    throw 'The renderer was not built from the fetched mark2haru master.'
}

$stage = (Resolve-Path 'build/installer/packages/io.github.imakris.briefutil/data').Path
if (Get-ChildItem -LiteralPath $stage -Force | Where-Object Name -NotIn 'bin', 'licenses') {
    throw 'Unexpected content outside the runtime and licenses directories.'
}
$work  = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP "test $([guid]::NewGuid())")
$root  = Join-Path $work.FullName 'briefutil installation'
$bin   = Join-Path $root 'bin'
$link  = Join-Path ([Environment]::GetFolderPath('Programs')) 'briefutil/briefutil.lnk'
$maintenance = Join-Path $root 'briefutil_maintenance.exe'
if (Test-Path -LiteralPath $link) {
    throw "Start Menu shortcut already exists at $link."
}

Write-Host "Installing $installer into $root"
& $installer.FullName install --root $root --accept-licenses --accept-messages --confirm-command | Out-Host
foreach ($file in @(
    'bin/briefutil.exe', 'bin/briefutil_cli.exe', 'bin/briefutil_app_build_info.ini',
    'bin/Qt6Core.dll', 'bin/qt.conf', 'bin/msvcp140.dll', 'bin/vcruntime140.dll', 'bin/platforms/qwindows.dll',
    'bin/qml/QtQuick/Controls/Basic/qmldir', 'bin/qml/QtQuick/Dialogs/qmldir',
    'licenses/briefutil.txt', 'licenses/mark2haru.txt', 'licenses/DejaVu.txt', 'licenses/miniz.txt',
    'licenses/runtime.txt', 'licenses/third-party.txt', 'licenses/LGPL-3.0.txt', 'licenses/GPL-3.0.txt',
    'licenses/Qt-GPL-exception-1.0.txt'
)) {
    if (!(Test-Path -LiteralPath (Join-Path $root $file) -PathType Leaf)) {
        throw "Missing installed file $file."
    }
}
$info = Get-Content "$bin/briefutil_app_build_info.ini"
if ("version=$version" -notin $info -or "git_commit=$env:GITHUB_SHA" -notin $info) {
    throw 'The installed application build information does not match this run.'
}
$shell = New-Object -ComObject WScript.Shell
if (!(Test-Path -LiteralPath $link) -or $shell.CreateShortcut($link).TargetPath -ne (Join-Path $bin 'briefutil.exe')) {
    throw 'Missing or incorrect Start Menu shortcut.'
}

# Compare the actual installed payload, excluding the maintenance tool and
# the installer's own bookkeeping at the root of the installation.
function Get-PayloadHashes($directory) {
    Get-ChildItem "$directory/bin", "$directory/licenses" -File -Recurse -Force | ForEach-Object {
        $relative = [IO.Path]::GetRelativePath($directory, $_.FullName)
        "$((Get-FileHash -LiteralPath $_.FullName).Hash) $relative"
    }
}
$hashes = Get-PayloadHashes $root
$diff = Compare-Object (Get-PayloadHashes $stage) $hashes
if ($diff) {
    $diff | Out-Host
    throw 'Installed files differ from the staged application.'
}
if ($hashes -match '\.(pdb|obj|lib|exp|debug|map|zip|7z)$') {
    throw 'Unexpected development material or nested archive in the installation.'
}
foreach ($dll in 'icu.dll', 'icuuc.dll', 'icuin.dll') {
    $systemDll = Join-Path ([Environment]::SystemDirectory) $dll
    if ((Test-Path -LiteralPath $systemDll) -and $hashes -like "$((Get-FileHash -LiteralPath $systemDll).Hash) *") {
        throw "The installer bundled the Windows copy of $dll."
    }
}
# Qt modules can require identical resources at distinct paths.
$duplicates = $hashes | Group-Object { $_.Substring(0, 64) } | Where-Object Count -gt 1
foreach ($duplicate in $duplicates) {
    Write-Host "$($duplicate.Count) installed files have matching content."
    $duplicate.Group | Write-Host
}
foreach ($exe in 'briefutil.exe', 'briefutil_cli.exe') {
    $headers = llvm-readobj --coff-debug-directory --file-headers --sections "$bin/$exe"
    if (!($headers -match 'Machine: IMAGE_FILE_MACHINE_AMD64') -or
        $headers -match 'Type: (CodeView|COFF)|SymbolCount: [1-9]|Name: \.z?debug') {
        throw "Expected a symbol-free x64 Release build of $exe."
    }
}
Write-Host "Verified $($hashes.Count) staged and installed files."

# Supply only the headless test plugin. Qt Quick imports, DLLs and fonts
# must come from the installed application, even on a runner with Qt.
Copy-Item "$env:QT_ROOT_DIR/plugins/platforms/qoffscreen.dll" $work.FullName
$examples = (Resolve-Path 'briefutil/examples/invoice').Path
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
$env:QT_PLUGIN_PATH = $env:QML_IMPORT_PATH = $env:QML2_IMPORT_PATH = $null
$env:BRIEFUTIL_TEMPLATE_DIR = Join-Path $work.FullName 'templates'
$env:BRIEFUTIL_OUTPUT_DIR   = $work.FullName
Push-Location $work.FullName
$gui = Start-Process -FilePath "$bin/briefutil.exe" -WindowStyle Hidden -PassThru `
    -RedirectStandardError "$work/gui.log" -Environment @{
        QT_QPA_PLATFORM = 'offscreen'
        QT_QPA_PLATFORM_PLUGIN_PATH = $work.FullName
        QT_QUICK_BACKEND = 'software'
        QT_FORCE_STDERR_LOGGING = '1'
    }
try {
    if ($gui.WaitForExit(5000) -or !(Test-Path 'templates/Max Mustermann.json')) {
        throw 'The installed Qt Quick app did not initialize the sender profiles and stay open.'
    }
    $qt = $gui.Modules | Where-Object ModuleName -Like 'Qt6*.dll'
    if (!($qt.ModuleName -contains 'Qt6Quick.dll') -or ($qt.FileName | Where-Object { (Split-Path $_) -ne $bin })) {
        throw "Unexpected Qt runtime paths: $($qt.FileName)"
    }
}
finally {
    if (!$gui.HasExited) {
        $gui.Kill()
        $gui.WaitForExit()
    }
    Get-Content gui.log
}
& "$bin/briefutil_cli.exe" --to 'Example Studio' --subject 'Delivery' --body 'Thank you.' --output letter.pdf
& "$bin/briefutil_cli.exe" --invoice-json "$examples/document.json" --invoice-template "$examples/template.json" `
    --output invoice.pdf --receipt receipt.json
$receipt = Get-Content receipt.json -Raw | ConvertFrom-Json
if ((Get-Item letter.pdf).Length -eq 0 -or $receipt.pdf_sha256 -ne (Get-FileHash invoice.pdf).Hash) {
    throw 'The installed CLI failed to generate a letter and a matching invoice and receipt.'
}
Pop-Location

$sentinel = Join-Path $root 'output_dir.conf'
$work.FullName | Set-Content -LiteralPath $sentinel
& $maintenance purge --accept-messages --confirm-command | Out-Host
$deadline = [DateTime]::UtcNow.AddSeconds(30)
while ((Test-Path $maintenance) -or (Test-Path $link) -or (Test-Path "$bin/*") -or (Test-Path "$root/licenses/*")) {
    if ([DateTime]::UtcNow -gt $deadline) {
        throw 'Removal left installed files or a Start Menu shortcut behind.'
    }
    Start-Sleep -Milliseconds 250
}
if ((Get-Content -LiteralPath $sentinel) -ne $work.FullName) {
    throw 'Removal did not preserve the user file in the installation directory.'
}

$release = New-Item -ItemType Directory -Path build/release
Copy-Item $installer.FullName $release.FullName
Copy-Item "$stage/licenses/runtime.txt" $release.FullName
$renderer | Set-Content build/release/mark2haru.txt
$digest = (Get-FileHash $installer.FullName).Hash.ToLowerInvariant()
"$digest  $($installer.Name)" | Set-Content "build/release/$($installer.Name).sha256" -Encoding ascii
Write-Host "Verified installation, startup, PDF generation and removal. SHA-256 $digest"
