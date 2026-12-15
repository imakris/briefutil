using namespace System.Windows.Automation

$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or !$env:RUNNER_TEMP) {
    throw 'The wizard test requires an ephemeral GitHub-hosted runner.'
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes

# IFW's --script replaces the packaged controller. Read the actual wizard
# through its own window handle, without activating any controls.
$installer = Get-Item 'build/briefutil_v*_windows_x64_unsigned.exe'
$expected  = 'Welcome', 'Installation Folder', 'Installation Summary', 'Installing', 'Finished'
$welcome   = 'Welcome to the briefutil Setup.'
$process   = [Diagnostics.Process]::Start($installer.FullName, '--lang en')
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(25)
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($process.WaitForExit(250)) {
            throw "Installer exited before showing Welcome with code $($process.ExitCode)."
        }
        $process.Refresh()
        if ($process.MainWindowHandle -eq [IntPtr]::Zero) {
            continue
        }

        try {
            $window = [AutomationElement]::FromHandle($process.MainWindowHandle)
            $items  = $window.FindAll([TreeScope]::Descendants, [Condition]::TrueCondition)
            $controls = foreach ($item in $items) {
                $info = $item.Current
                if (!$info.IsOffscreen -and !$info.BoundingRectangle.IsEmpty) {
                    [pscustomobject]@{
                        Type   = $info.ControlType.ProgrammaticName
                        Name   = $info.Name
                        Bounds = $info.BoundingRectangle
                    }
                }
            }
        }
        catch [ElementNotAvailableException] {
            # IFW rebuilds the list when the controller changes page visibility.
            continue
        }

        $pages = $controls | Where-Object Type -eq ControlType.ListItem | Sort-Object { $_.Bounds.Top }
        $text  = $controls | Where-Object Type -eq ControlType.Text
        if (($pages.Name -join '|') -ceq ($expected -join '|') -and $text.Name -ccontains $welcome) {
            $controls | Format-Table -AutoSize | Out-Host
            return
        }
    }
    $controls | Format-Table -AutoSize | Out-Host
    throw "Expected '$welcome' and sidebar pages $($expected -join ', ')."
}
finally {
    if (!$process.HasExited) {
        $process.Kill()
        if (!$process.WaitForExit(5000)) {
            throw 'The wizard process did not exit.'
        }
    }
    $process.Dispose()
}
