#requires -Version 5.1
<#
    config_gui_test.ps1
    Acceptance tests for the gd-arena-fix configuration GUI.

    Run with Windows PowerShell 5.1:
      powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File tests\config_gui_test.ps1

    The tests use the production core functions and the actual WinForms form.
    Forms are shown, exercised and disposed; no window is left behind.
#>
param(
    [switch]$CoreOnly,
    [switch]$KeepArtifacts
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$script:Root = Split-Path -Parent $PSScriptRoot
Set-Location $script:Root
$script:BuildDir = Join-Path $script:Root 'build'
$script:TestDir = Join-Path $script:BuildDir 'gui\test-tmp'
$script:ArtifactDir = Join-Path $script:BuildDir 'gui'
$script:ApiCounter = 0
$script:Pass = 0
$script:Fail = 0
$script:Failures = @()
$script:Forms = @()

function Remove-TestTree {
    # Recursive deletes are only allowed inside this repository's build
    # directory. Resolve both paths first so "..", junctions and relative
    # spellings cannot escape it.
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { throw 'Refusing to delete an empty path.' }
    $full = [System.IO.Path]::GetFullPath($Path)
    $buildFull = [System.IO.Path]::GetFullPath($script:BuildDir)
    $prefix = $buildFull
    if (-not $prefix.EndsWith([System.IO.Path]::DirectorySeparatorChar)) {
        $prefix += [System.IO.Path]::DirectorySeparatorChar
    }
    if (-not $full.StartsWith($prefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to delete a path outside build: $full"
    }
    if ($full.TrimEnd([System.IO.Path]::DirectorySeparatorChar) -ieq $buildFull.TrimEnd([System.IO.Path]::DirectorySeparatorChar)) {
        throw 'Refusing to delete the build directory itself.'
    }
    if (Test-Path -LiteralPath $full) { Remove-Item -LiteralPath $full -Recurse -Force }
}

function Write-TestCase {
    param([string]$Name)
    Write-Host ("`n[{0}] {1}" -f (Get-Date).ToString('HH:mm:ss'), $Name) -ForegroundColor Cyan
}

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) { throw $Message }
}

function Assert-Equal {
    param($Actual, $Expected, [string]$Message)
    if ([string]$Actual -cne [string]$Expected) {
        throw ("{0} (got [{1}], expected [{2}])" -f $Message, $Actual, $Expected)
    }
}

function Assert-Match {
    param([string]$Text, [string]$Pattern, [string]$Message)
    if ($Text -notmatch $Pattern) { throw ("{0} (text did not match {1})" -f $Message, $Pattern) }
}

function Invoke-Test {
    param([string]$Name, [scriptblock]$Body)
    Write-TestCase $Name
    try {
        & $Body
        $script:Pass++
        Write-Host "PASS $Name" -ForegroundColor Green
    } catch {
        $script:Fail++
        $script:Failures += "$Name : $($_.Exception.Message)"
        Write-Host "FAIL $Name : $($_.Exception.Message)" -ForegroundColor Red
        Write-Host $_.ScriptStackTrace -ForegroundColor DarkRed
    }
}

function New-TestFile {
    param([string]$Name, [string]$Text, [System.Text.Encoding]$Encoding = $null)
    if ($null -eq $Encoding) { $Encoding = [System.Text.Encoding]::ASCII }
    $path = Join-Path $script:TestDir $Name
    $directory = Split-Path -Parent $path
    if (-not (Test-Path -LiteralPath $directory)) { New-Item -ItemType Directory -Path $directory -Force | Out-Null }
    [System.IO.File]::WriteAllText($path, $Text, $Encoding)
    return $path
}

function Get-ApiCopy {
    param([string]$Path)
    $script:ApiCounter++
    $copy = Join-Path $script:TestDir ("api-read-{0}-{1}.ini" -f $script:ApiCounter, [System.Guid]::NewGuid().ToString('N'))
    [System.IO.File]::Copy($Path, $copy, $true)
    return $copy
}

function Get-TestMaxBottom {
    param($Parent)
    $maximum = 0
    foreach ($child in $Parent.Controls) {
        $bottom = [int]$child.Bottom
        if ($child.Controls.Count -gt 0) {
            $nested = Get-TestMaxBottom -Parent $child
            if ($nested -gt $bottom) { $bottom = $nested }
        }
        if ($bottom -gt $maximum) { $maximum = $bottom }
    }
    return $maximum
}

function Get-TestControlsByAccessibleName {
    # Counts real controls with an exact accessible name so a moved value
    # cannot be duplicated on a second page without the test noticing.
    param($Parent, [string]$Name)
    $found = New-Object System.Collections.ArrayList
    $walk = $null
    $walk = {
        param($node)
        foreach ($child in @($node.Controls)) {
            if ([string]$child.AccessibleName -ceq $Name) { [void]$found.Add($child) }
            if ($child.Controls.Count -gt 0) { & $walk $child }
        }
    }
    & $walk $Parent
    return @($found)
}

function Assert-ScreenshotMatchesForm {
    # The capture must cover the whole form, not just the client area, so the
    # fixed save bar is visibly present in the artifact.
    param($Context, [string]$Path, [string]$Name)
    Assert-True (Test-Path -LiteralPath $Path) "$Name exists"
    Assert-True ((Get-Item -LiteralPath $Path).Length -gt 10000) "$Name has content"
    $image = [System.Drawing.Image]::FromFile($Path)
    try {
        Assert-Equal $image.Width $Context.Form.Width "$Name width matches the whole form"
        Assert-Equal $image.Height $Context.Form.Height "$Name height matches the whole form"
    } finally {
        $image.Dispose()
    }
    # DrawToBitmap offsets client content by the window frame, so locate the
    # accent-coloured save button in the lower-right region rather than using
    # its client coordinates directly. This catches a clipped save bar.
    $bitmap = [System.Drawing.Bitmap]::FromFile($Path)
    try {
        $minX = $bitmap.Width; $maxX = -1; $minY = $bitmap.Height; $maxY = -1
        $startY = [int]($bitmap.Height * 0.66)
        for ($y = $startY; $y -lt $bitmap.Height; $y += 2) {
            for ($x = [int]($bitmap.Width * 0.5); $x -lt $bitmap.Width; $x += 2) {
                $pixel = $bitmap.GetPixel($x, $y)
                if ($pixel.B -gt 190 -and $pixel.B -lt 245 -and $pixel.G -gt 80 -and $pixel.G -lt 140 -and $pixel.R -lt 80) {
                    if ($x -lt $minX) { $minX = $x }
                    if ($x -gt $maxX) { $maxX = $x }
                    if ($y -lt $minY) { $minY = $y }
                    if ($y -gt $maxY) { $maxY = $y }
                }
            }
        }
        Assert-True ($maxX -gt $minX -and $maxY -gt $minY) "$Name contains the save button"
        Assert-True (($maxX - $minX) -ge 60 -and ($maxY - $minY) -ge 20) "$Name shows the full save button"
    } finally {
        $bitmap.Dispose()
    }
}

function Assert-ComboTextFits {
    # A DropDownList combo clips its selected caption without any layout error,
    # so measure the rendered text against the usable width (minus the arrow
    # button) instead of trusting control bounds.
    param($Combo, [string]$Name)
    Assert-True ($null -ne $Combo.SelectedItem) "$Name has a selection"
    $text = [string]$Combo.SelectedItem.Label
    $needed = [System.Windows.Forms.TextRenderer]::MeasureText($text, $Combo.Font).Width
    $available = $Combo.ClientSize.Width - 24
    Assert-True ($needed -le $available) ("{0} label is clipped: needs {1}px, has {2}px ('{3}')" -f $Name, $needed, $available, $text)
}

function Read-TestText {
    param([string]$Path, [System.Text.Encoding]$Encoding = $null)
    if ($null -eq $Encoding) {
        $bytes = [System.IO.File]::ReadAllBytes($Path)
        if ($bytes.Length -ge 2 -and $bytes[0] -eq 0xFF -and $bytes[1] -eq 0xFE) {
            return [System.Text.Encoding]::Unicode.GetString($bytes, 2, $bytes.Length - 2)
        }
        return [System.Text.Encoding]::UTF8.GetString($bytes)
    }
    return [System.IO.File]::ReadAllText($Path, $Encoding)
}

function Get-BytesKey {
    param([byte[]]$Bytes)
    return ($Bytes -join ',')
}

function New-TestMonitor {
    param(
        [string]$Device, [string]$Target, [string]$Name,
        [int]$Left = 0, [int]$Top = 0, [int]$Width = 1920, [int]$Height = 1080,
        [bool]$Primary = $false
    )
    return (New-GdSyntheticMonitor -Device $Device -Target $Target -Name $Name -Left $Left -Top $Top -Width $Width -Height $Height -Primary $Primary)
}

function New-TestForm {
    param([string]$ConfigPath, $Model, $Monitors)
    $ctx = New-GdConfigForm -ConfigPath $ConfigPath -Model $Model -Monitors $Monitors -NonInteractive
    $script:Forms += $ctx
    return $ctx
}

function Get-TestModeValue {
    param($Context)
    $combo = $Context.Controls.ModeCombo
    if ($null -eq $combo -or $null -eq $combo.SelectedItem) { return $null }
    return [string]$combo.SelectedItem.Value
}

function Select-TestMode {
    # Drives the real Monitor management mode dropdown like a user choice.
    param($Context, [string]$Value)
    $combo = $Context.Controls.ModeCombo
    for ($i = 0; $i -lt $combo.Items.Count; $i++) {
        if ([string]$combo.Items[$i].Value -ceq $Value) {
            $combo.SelectedIndex = $i
            return
        }
    }
    throw "monitor management mode '$Value' is not listed"
}

function Get-TestDescendants {
    param($Parent)
    $found = New-Object System.Collections.ArrayList
    $walk = $null
    $walk = {
        param($node)
        foreach ($child in @($node.Controls)) {
            [void]$found.Add($child)
            if ($child.Controls.Count -gt 0) { & $walk $child }
        }
    }
    & $walk $Parent
    return @($found)
}

function Get-TestVisibleRows {
    param($Table)
    return @($Table.Controls | Where-Object { $_.Visible })
}

function Get-TestHeaderGap {
    # Unused vertical space inside the white band: its height minus the padded
    # content box. Child coordinates are translated from the flow panel into
    # the panel, and the child's own bottom margin is included, so a hidden
    # row cannot hide behind a coincidental padding subtraction.
    param($Context)
    $panel = $Context.Controls.RoutingPanel
    $layout = $Context.Controls.RoutingLayout
    $contentBottom = [int]$layout.Top
    foreach ($child in @($layout.Controls)) {
        if (-not $child.Visible) { continue }
        $childBottom = [int]$layout.Top + [int]$child.Bottom + [int]$child.Margin.Bottom
        if ($childBottom -gt $contentBottom) { $contentBottom = $childBottom }
    }
    return [int]($panel.Height - $contentBottom - $panel.Padding.Bottom)
}

function Close-TestForms {
    foreach ($ctx in @($script:Forms)) {
        try {
            if ($null -ne $ctx -and $null -ne $ctx.Form -and -not $ctx.Form.IsDisposed) {
                $ctx.AllowClose = $true
                $ctx.Form.Close()
                $ctx.Form.Dispose()
            }
        } catch { }
    }
    $script:Forms = @()
    if ($script:GuiLoaded) { [System.Windows.Forms.Application]::DoEvents() }
}

if (-not ('GdTestIniApi' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class GdTestIniApi
{
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    public static extern uint GetPrivateProfileStringW(string section, string key, string def, StringBuilder ret, uint size, string path);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    public static extern uint GetPrivateProfileIntW(string section, string key, int def, string path);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    public static extern uint GetPrivateProfileSectionW(string section, StringBuilder ret, uint size, string path);
    public static string Get(string path, string section, string key) {
        StringBuilder b = new StringBuilder(8192);
        uint n = GetPrivateProfileStringW(section, key, "\u0001MISSING\u0001", b, (uint)b.Capacity, path);
        if (n == 0) return "<empty-or-missing>";
        return b.ToString();
    }
    public static int GetInt(string path, string section, string key, int def) {
        return (int)GetPrivateProfileIntW(section, key, def, path);
    }
    public static string Section(string path, string section) {
        StringBuilder b = new StringBuilder(16384);
        uint n = GetPrivateProfileSectionW(section, b, (uint)b.Capacity, path);
        if (n == 0) return "";
        return b.ToString().Replace("\0", "|");
    }
}
'@ -Language CSharp
}

. (Join-Path $script:Root 'GdArenaConfig.Core.ps1')
$script:GuiLoaded = $false
if (-not $CoreOnly) {
    . (Join-Path $script:Root 'gd-arena-config.ps1') -NoGui
    $script:GuiLoaded = $true
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing
}

if ((Test-Path -LiteralPath $script:TestDir)) { Remove-TestTree -Path $script:TestDir }
New-Item -ItemType Directory -Path $script:TestDir -Force | Out-Null

# Screenshots must stay inside build as well.
$artifactFull = [System.IO.Path]::GetFullPath($script:ArtifactDir)
$buildFull = [System.IO.Path]::GetFullPath($script:BuildDir)
if (-not $artifactFull.StartsWith($buildFull, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Artifact directory escapes build: $artifactFull"
}

try {
    Invoke-Test 'source files use UTF-8 BOM (PowerShell 5.1 Unicode safety)' {
        foreach ($name in @('GdArenaConfig.Core.ps1', 'gd-arena-config.ps1', 'tests\config_gui_test.ps1')) {
            $path = Join-Path $script:Root $name
            $bytes = [System.IO.File]::ReadAllBytes($path)
            Assert-True ($bytes.Length -gt 3) "$name is not empty"
            Assert-True ($bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF) "$name must start with a UTF-8 BOM"
        }
    }

    Invoke-Test 'test cleanup refuses paths outside the owned build directory' {
        $threw = $false
        try { Remove-TestTree -Path (Join-Path $script:Root 'docs') } catch { $threw = $true }
        Assert-True $threw 'a path outside build is refused'
        Assert-True (Test-Path -LiteralPath (Join-Path $script:Root 'docs\config-gui.md')) 'the refused path was not deleted'
        $threwRoot = $false
        try { Remove-TestTree -Path $script:BuildDir } catch { $threwRoot = $true }
        Assert-True $threwRoot 'the build root itself is refused'
    }

    Invoke-Test 'shipped INI loads, round-trips byte-identically and is never written' {
        $path = Join-Path $script:Root 'gd-arena-fix.ini'
        $beforeHash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        $beforeBytes = [System.IO.File]::ReadAllBytes($path)
        $model = Gd-ReadConfig -Path $path
        Assert-True $model.Exists 'shipped INI exists'
        Assert-True (-not $model.CreatedFromDefaults) 'shipped INI is not a generated model'
        Assert-Equal $model.Display.Width.Value 3840 'Width is the game default'
        Assert-Equal $model.Display.Height.Value 2160 'Height is the game default'
        Assert-Equal $model.Display.Refresh.Value 60 'Refresh is the native 60 Hz'
        Assert-Equal $model.Display.AnimationTiming.Value 0 'AnimationTiming is native'
        Assert-Equal $model.Display.NoteSmoothing.Value $false 'NoteSmoothing is native (off)'
        Assert-Equal $model.Display.DisableLive2D.Value $false 'legacy DisableLive2D is native (off)'
        Assert-Equal $model.Display.DisableSideCompositing.Value $false 'legacy DisableSideCompositing is native (off)'
        Assert-Equal $model.Routing.Enabled.Value $true 'routing is on by default'
        Assert-True $model.Routing.Enabled.Present 'shipped INI has an active [outputs] section'
        Assert-Equal $model.Routing.MissingMonitor.Value 'disable' 'MissingMonitor'
        Assert-Equal $model.Routing.Routes['main'].Enabled.Value $true 'main output on by default'
        Assert-Equal $model.Routing.Routes['main'].Monitor.Value 'primary' 'main monitor seed'
        foreach ($key in @('left', 'right', 'touch')) {
            Assert-Equal $model.Routing.Routes[$key].Enabled.Value $false ("$key output off by default")
            Assert-Equal $model.Routing.Routes[$key].Monitor.Value 'primary' ("$key monitor seed")
            Assert-Equal $model.Routing.Routes[$key].Fit.Value 'contain' ("$key fit seed")
        }
        Assert-Equal $model.Routing.Routes['left'].RenderLive2D.Value $true 'left RenderLive2D'
        Assert-Equal $model.Routing.Routes['right'].RenderLive2D.Value $true 'right RenderLive2D'
        Assert-True (-not $model.Routing.Routes['main'].HasRenderLive2D) 'main has no RenderLive2D field'
        Assert-Equal $model.Validation.Errors.Count 0 'no validation errors'
        $plan = Get-GdSavePlan -Model $model
        $text = ConvertTo-GdIniText -Model $model -Plan $plan
        Assert-Equal $text $model.SourceText 'serializer round-trip is exact'
        Assert-Match $text '60 Hz is the Game default' 'INI documents the 60 Hz Game default'
        Assert-Match $text 'Physical refresh still comes from Windows' 'INI does not promise a forced monitor rate'
        Assert-Match $text 'independent of the monitor used for presentation' 'INI separates render from destination resolution'
        Assert-Match $text '\[outputs\]\r\nEnabled=1' 'routing documented as enabled'
        Assert-Match $text '\[output\.left\][\s\S]*RenderLive2D=1' 'left RenderLive2D key present'
        Assert-Match $text '\[output\.right\][\s\S]*RenderLive2D=1' 'right RenderLive2D key present'
        Assert-Equal (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash $beforeHash 'hash unchanged'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($path))) (Get-BytesKey $beforeBytes) 'bytes unchanged'
    }

    Invoke-Test 'missing display keys expose runtime defaults without writing them' {
        $path = New-TestFile 'defaults.ini' "[display]`r`n; empty display section`r`n"
        $model = Gd-ReadConfig -Path $path
        Assert-Equal $model.Display.Width.Value 1920 'runtime Width default'
        Assert-Equal $model.Display.Height.Value 1080 'runtime Height default'
        Assert-Equal $model.Display.Refresh.Value 60 'runtime Refresh default'
        Assert-Equal $model.Display.AnimationTiming.Value 0 'runtime AnimationTiming default'
        Assert-Equal $model.Display.DisableLive2D.Value $true 'runtime DisableLive2D default'
        Assert-Equal $model.Display.DisableSideCompositing.Value $true 'runtime side default'
        Assert-True $model.Display.Width.UsingDefault 'Width marked as default'
        Assert-Equal $model.Routing.Enabled.Value $false 'an existing legacy file stays in legacy mode'
        Assert-True (-not $model.Routing.Routes['left'].RenderLive2D.Present) 'RenderLive2D is absent'
        Assert-Equal $model.Routing.Routes['left'].RenderLive2D.Value $true 'absent RenderLive2D means on'
        Assert-Equal $model.Routing.Routes['right'].RenderLive2D.Value $true 'absent RenderLive2D means on (right)'
        $plan = Get-GdSavePlan -Model $model
        Assert-Equal $plan.Sections['display'].Count 0 'no display keys are invented'
        Assert-Equal $plan.Sections['outputs'].Count 0 'no routing keys are invented'
        Assert-Equal $plan.Sections['output.left'].Count 0 'no side keys are invented'
    }

    Invoke-Test 'missing target starts from the recommended setup and writes it only on save' {
        $path = Join-Path $script:TestDir 'brand-new.ini'
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
        $model = Gd-ReadConfig -Path $path
        Assert-True (-not $model.Exists) 'missing target is not marked as existing'
        Assert-True $model.CreatedFromDefaults 'missing target exposes the recommended model'
        Assert-True (-not (Test-Path -LiteralPath $path)) 'loading a missing target never writes it'
        Assert-Equal $model.Display.Width.Value 3840 'recommended Width is the game default'
        Assert-Equal $model.Display.Height.Value 2160 'recommended Height is the game default'
        Assert-Equal $model.Display.Refresh.Value 60 'recommended Refresh is native 60 Hz'
        Assert-Equal $model.Display.AnimationTiming.Value 0 'recommended AnimationTiming is native'
        Assert-Equal $model.Display.NoteSmoothing.Value $false 'recommended NoteSmoothing is native (off)'
        Assert-Equal $model.Display.Diagnostics.Value $false 'recommended Diagnostics off'
        Assert-Equal $model.Display.DisableLive2D.Value $false 'recommended legacy DisableLive2D off'
        Assert-Equal $model.Display.DisableSideCompositing.Value $false 'recommended legacy side disable off'
        Assert-Equal $model.Routing.Enabled.Value $true 'recommended routing is on'
        Assert-Equal $model.Routing.Routes['main'].Enabled.Value $true 'recommended main output on'
        Assert-Equal $model.Routing.Routes['main'].Monitor.Value 'primary' 'recommended main monitor'
        Assert-Equal $model.Routing.Routes['touch'].Enabled.Value $false 'recommended touch output off'
        Assert-Equal $model.Routing.Routes['left'].RenderLive2D.Value $true 'recommended left RenderLive2D'
        $plan = Get-GdSavePlan -Model $model
        Assert-Equal $plan.Sections['display']['Width'] '3840' 'game-default Width is written explicitly'
        Assert-Equal $plan.Sections['display']['Height'] '2160' 'game-default Height is written explicitly'
        Assert-Equal $plan.Sections['display']['Refresh'] '60' 'native Refresh is written explicitly'
        Assert-Equal $plan.Sections['display']['AnimationTiming'] '0' 'native AnimationTiming is written explicitly'
        Assert-Equal $plan.Sections['display']['DisableLive2D'] '0' 'legacy disable written explicitly'
        Assert-Equal $plan.Sections['display']['NoteSmoothing'] '0' 'native NoteSmoothing written explicitly'
        Assert-Equal $plan.Sections['outputs']['Enabled'] '1' 'routing written explicitly'
        Assert-Equal $plan.Sections['output.main']['Monitor'] 'primary' 'main monitor written explicitly'
        Assert-Equal $plan.Sections['output.main']['Width'] '0' 'main geometry seeded'
        Assert-Equal $plan.Sections['output.main']['Height'] '0' 'main geometry seeded'
        Assert-Equal $plan.Sections['output.left']['Enabled'] '0' 'left seeded off'
        Assert-Equal $plan.Sections['output.left']['RenderLive2D'] '1' 'left RenderLive2D seeded on'
        $null = Save-GdConfig -Model $model -Path $path
        Assert-True (Test-Path -LiteralPath $path) 'save creates the missing target'
        $apiPath = Get-ApiCopy $path
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 3840 'Win32 reads Width'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Height', 0)) 2160 'Win32 reads Height'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 60)) 60 'Win32 reads native Refresh 60'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'AnimationTiming', 7)) 0 'Win32 reads native AnimationTiming 0'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableLive2D', 1)) 0 'Win32 reads legacy disable off'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'NoteSmoothing', 1)) 0 'Win32 reads native NoteSmoothing off'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'outputs', 'Enabled', 0)) 1 'Win32 reads routing on'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Enabled', 0)) 1 'Win32 reads main on'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.main', 'Monitor')) 'primary' 'Win32 reads main monitor'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Width', 99)) 0 'Win32 reads main width'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Height', 99)) 0 'Win32 reads main height'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'Enabled', 1)) 0 'Win32 reads left off'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'RenderLive2D', 0)) 1 'Win32 reads left RenderLive2D'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'RenderLive2D', 0)) 1 'Win32 reads right RenderLive2D'
        $text = Read-TestText $path
        Assert-Match $text 'New configuration created' 'generated file has a short header comment'
        $reloaded = Gd-ReadConfig -Path $path
        Assert-True $reloaded.Exists 'saved file exists'
        Assert-True (-not $reloaded.CreatedFromDefaults) 'reload is a normal existing file'
        Assert-Equal $reloaded.Display.Refresh.Value 60 'reload keeps the native Refresh'
        Assert-Equal $reloaded.Routing.Routes['main'].Enabled.Value $true 'reload keeps main on'
        Assert-Equal $reloaded.Routing.Routes['left'].RenderLive2D.Value $true 'reload keeps RenderLive2D'
    }

    Invoke-Test 'existing empty, legacy and all-off files keep their fallbacks and are not migrated' {
        $empty = New-TestFile 'empty-existing.ini' ''
        $emptyModel = Gd-ReadConfig -Path $empty
        Assert-True $emptyModel.Exists 'empty file exists'
        Assert-True (-not $emptyModel.CreatedFromDefaults) 'empty file is not the recommended preset'
        Assert-Equal $emptyModel.Routing.Enabled.Value $false 'empty file stays in legacy mode'
        Assert-Equal $emptyModel.Display.Refresh.Value 60 'empty file keeps the runtime Refresh fallback'
        Assert-Equal $emptyModel.Display.AnimationTiming.Value 0 'empty file keeps the runtime timing fallback'
        $emptyPlan = Get-GdSavePlan -Model $emptyModel
        foreach ($section in @('display', 'outputs', 'output.main', 'output.left', 'output.right', 'output.touch')) {
            Assert-Equal $emptyPlan.Sections[$section].Count 0 "empty file invents no $section keys"
        }
        $null = Save-GdConfig -Model $emptyModel -Path $empty
        Assert-Equal ([System.IO.File]::ReadAllBytes($empty)).Length 0 'empty file stays empty'

        $legacyText = "[display]`r`nWidth=1280`r`nHeight=720`r`nRefresh=144`r`nAnimationTiming=1`r`nNoteSmoothing=0`r`nDiagnostics=1`r`nDisableLive2D=0`r`nDisableSideCompositing=0`r`n"
        $legacy = New-TestFile 'legacy-existing.ini' $legacyText
        $legacyModel = Gd-ReadConfig -Path $legacy
        Assert-Equal $legacyModel.Routing.Enabled.Value $false 'legacy file does not enable routing'
        Assert-Equal $legacyModel.Display.Refresh.Value 144 'legacy Refresh kept'
        Assert-Equal $legacyModel.Display.AnimationTiming.Value 1 'legacy AnimationTiming kept'
        Assert-Equal $legacyModel.Display.DisableLive2D.Value $false 'legacy explicit 0 kept'
        $legacyPlan = Get-GdSavePlan -Model $legacyModel
        Assert-Equal $legacyPlan.Sections['outputs'].Count 0 'legacy save adds no [outputs] keys'
        Assert-Equal $legacyPlan.Sections['output.main'].Count 0 'legacy save adds no main route'
        $legacyOut = ConvertTo-GdIniText -Model $legacyModel -Plan $legacyPlan
        Assert-True (-not ($legacyOut -match '(?m)^\[output')) 'legacy text gains no routing section'
        $null = Save-GdConfig -Model $legacyModel -Path $legacy
        $legacyReloaded = Gd-ReadConfig -Path $legacy
        Assert-Equal $legacyReloaded.Routing.Enabled.Value $false 'legacy reload stays legacy'
        Assert-Equal $legacyReloaded.Display.Refresh.Value 144 'legacy reload keeps Refresh'
        Assert-Equal $legacyReloaded.Display.DisableSideCompositing.Value $false 'legacy reload keeps side setting'

        $alloff = New-TestFile 'alloff-existing.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=0`r`n[output.left]`r`nEnabled=0`r`n[output.right]`r`nEnabled=0`r`n[output.touch]`r`nEnabled=0`r`n"
        $alloffModel = Gd-ReadConfig -Path $alloff
        Assert-Equal $alloffModel.Routing.Enabled.Value $true 'all-off file keeps routing on'
        Assert-Equal $alloffModel.Routing.Routes['main'].Enabled.Value $false 'all-off main stays off'
        Assert-Equal $alloffModel.Validation.Notice 'alloff' 'all-off notice'
        $alloffPlan = Get-GdSavePlan -Model $alloffModel
        Assert-Equal $alloffPlan.Sections['output.main']['Enabled'] '0' 'all-off save keeps main off'
        $null = Save-GdConfig -Model $alloffModel -Path $alloff
        $alloffReloaded = Gd-ReadConfig -Path $alloff
        Assert-Equal $alloffReloaded.Routing.Routes['main'].Enabled.Value $false 'no automatic main enable'
    }

    Invoke-Test 'RenderLive2D is strict per side, inert when off and preserved verbatim' {
        $text = "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`nRenderLive2D=0`r`n[output.left]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY9`r`nRenderLive2D=yes`r`n[output.right]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n"
        $path = New-TestFile 'renderlive2d.ini' $text
        $model = Gd-ReadConfig -Path $path
        Assert-True (-not $model.Routing.Routes['main'].HasRenderLive2D) 'main has no RenderLive2D field'
        Assert-True (-not $model.Routing.Routes['touch'].HasRenderLive2D) 'touch has no RenderLive2D field'
        Assert-True (-not $model.Routing.Routes['left'].RenderLive2D.Valid) 'invalid disabled value stays visible'
        Assert-Equal $model.Routing.Routes['left'].RenderLive2D.Raw 'yes' 'raw value is not normalized'
        Assert-True (-not $model.Routing.Routes['left'].RenderLive2D.Touched) 'loaded value is not marked as edited'
        Assert-Equal (@($model.Validation.Errors)).Count 0 'disabled invalid value is inert'
        $plan = Get-GdSavePlan -Model $model
        $out = ConvertTo-GdIniText -Model $model -Plan $plan
        Assert-Match $out '(?m)^RenderLive2D=yes' 'disabled invalid raw is preserved on save'
        Assert-Match $out '\[output\.main\]\r\nEnabled=1\r\nMonitor=primary\r\nRenderLive2D=0' 'main key stays an unknown preserved line'
        Assert-True (-not $plan.Sections['output.main'].Contains('RenderLive2D')) 'main key is not managed'
        Assert-True (-not $plan.Sections['output.right'].Contains('RenderLive2D')) 'absent enabled side key is not invented'
        $null = Save-GdConfig -Model $model -Path $path
        $apiPath = Get-ApiCopy $path
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.left', 'RenderLive2D')) 'yes' 'Win32 keeps the invalid raw value'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.main', 'RenderLive2D')) '0' 'Win32 keeps the unknown main value'

        $absent = New-TestFile 'renderlive2d-absent.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.left]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n"
        $absentModel = Gd-ReadConfig -Path $absent
        Assert-True $absentModel.Routing.Routes['left'].RenderLive2D.UsingDefault 'absent side key uses default'
        Assert-Equal $absentModel.Routing.Routes['left'].RenderLive2D.Value $true 'absent side key defaults to on'
        Assert-True $absentModel.Routing.Routes['left'].RenderLive2D.Valid 'absent side key is valid'
        Assert-True (-not (Get-GdSavePlan -Model $absentModel).Sections['output.left'].Contains('RenderLive2D')) 'absent key is not invented'

        $model.Routing.Routes['right'].RenderLive2D.Raw = '2'
        $model.Routing.Routes['right'].RenderLive2D.Present = $true
        $model.Routing.Routes['right'].RenderLive2D.Touched = $true
        $null = Update-GdModel -Model $model -Monitors @()
        $messages = @($model.Validation.Errors | ForEach-Object { $_.Message }) -join '|'
        Assert-Match $messages 'right\.RenderLive2D must be exactly 0 or 1' 'enabled invalid value is an error'
        $model.Routing.Routes['right'].RenderLive2D.Raw = ''
        $null = Update-GdModel -Model $model -Monitors @()
        $messages = @($model.Validation.Errors | ForEach-Object { $_.Message }) -join '|'
        Assert-Match $messages 'right\.RenderLive2D is empty' 'empty value is invalid'
        $before = Get-BytesKey ([System.IO.File]::ReadAllBytes($path))
        $threw = $false
        try { $null = Save-GdConfig -Model $model -Path $path } catch { $threw = $true }
        Assert-True $threw 'invalid enabled value refuses to save'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($path))) $before 'failed save leaves the file untouched'
    }

    Invoke-Test 'save/reload preserves comments, unknown keys, Unicode, disabled routes and encoding' {
        $text = "; top comment`r`n[display]`r`nWidth=1920`r`n; keep this`r`nHeight=1080`r`nMystery=42`r`nRefresh=120`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`n`r`n[other]`r`nFoo=Bar`r`nComment=Grüße`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY9`r`nRenderLive2D=0`r`n[output.right]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY9`r`nRenderLive2D=1`r`n[output.touch]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY9`r`nX=-120`r`nY=40`r`nWidth=800`r`nHeight=1280`r`nFit=stretch`r`n"
        $encoding = [System.Text.UnicodeEncoding]::new($false, $true)
        $path = New-TestFile 'unicode.ini' $text $encoding
        $originalBytes = [System.IO.File]::ReadAllBytes($path)
        $model = Gd-ReadConfig -Path $path
        Assert-Equal $model.Encoding 'utf16le' 'UTF-16 LE detected'
        $model.Display.Refresh.Raw = '144'
        $model.Display.Refresh.Touched = $true
        $result = Save-GdConfig -Model $model -Path $path -CreateBackup $true
        Assert-True ($null -ne $result.BackupPath -and (Test-Path -LiteralPath $result.BackupPath)) 'backup created'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($result.BackupPath))) (Get-BytesKey $originalBytes) 'backup is the original'
        $after = [System.IO.File]::ReadAllText($path, $encoding)
        Assert-Match $after '; keep this' 'comment preserved'
        Assert-Match $after 'Mystery=42' 'unknown display key preserved'
        Assert-Match $after '\[other\]' 'unknown section preserved'
        Assert-Match $after 'Foo=Bar' 'unknown key preserved'
        Assert-Match $after 'Grüße' 'Unicode preserved'
        Assert-Match $after 'Refresh=144' 'changed value written'
        Assert-Match $after 'Enabled=0' 'disabled route remains off'
        Assert-Match $after 'Monitor=\\\\.\\DISPLAY9' 'disabled route monitor preserved'
        Assert-Match $after 'X=-120' 'disabled route negative X preserved'
        Assert-Match $after 'Fit=stretch' 'disabled route fit preserved'
        Assert-Match $after '(?m)^RenderLive2D=0' 'disabled left RenderLive2D preserved'
        Assert-Match $after '(?m)^RenderLive2D=1' 'disabled right RenderLive2D preserved'
        $apiPath = Get-ApiCopy $path
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 60)) 144 'Win32 API reads Refresh'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'display', 'Mystery')) '42' 'Win32 API reads unknown key'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'other', 'Comment')) 'Grüße' 'Win32 API reads Unicode'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.touch', 'Monitor')) '\\.\DISPLAY9' 'Win32 API reads selector'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.left', 'RenderLive2D')) '0' 'Win32 API reads left RenderLive2D'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.right', 'RenderLive2D')) '1' 'Win32 API reads right RenderLive2D'
        $reloaded = Gd-ReadConfig -Path $path
        Assert-Equal $reloaded.Display.Refresh.Value 144 'reload sees changed value'
        Assert-Equal $reloaded.Routing.Routes['touch'].Enabled.Value $false 'disabled route reloaded'
        Assert-Equal $reloaded.Routing.Routes['left'].RenderLive2D.Value $false 'left RenderLive2D reloaded'
        Assert-Equal $reloaded.Routing.Routes['right'].RenderLive2D.Value $true 'right RenderLive2D reloaded'
    }

    Invoke-Test 'later duplicate sections are inert and preserved only as comments' {
        $path = New-TestFile 'dupsections.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`n[display]`r`nRefresh=240`r`nUnknown=KeepMe`r`n[other]`r`nX=1`r`n"
        $model = Gd-ReadConfig -Path $path
        Assert-Equal $model.Display.Refresh.Value 60 'later section Refresh is ignored'
        Assert-True ($model.Display.Refresh.Present -eq $false) 'ignored key is not present'
        $plan = Get-GdSavePlan -Model $model
        $out = ConvertTo-GdIniText -Model $model -Plan $plan
        Assert-Match $out '; Duplicate section \[display\]' 'duplicate section documented'
        Assert-Match $out '; Refresh=240' 'ignored key preserved as comment'
        Assert-Match $out '; Unknown=KeepMe' 'ignored unknown key preserved as comment'
        Assert-True (-not ($out -match '(?m)^\s*Refresh\s*=')) 'no active Refresh was activated'
        $saved = New-TestFile 'dupsections-saved.ini' $out
        $apiPath = Get-ApiCopy $saved
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 60)) 60 'Win32 API still sees default Refresh'
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 1920 'first section Width active'
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'other', 'X')) '1' 'unrelated section preserved'
    }

    Invoke-Test 'duplicate case-insensitive keys consolidate to the runtime-effective value' {
        $path = New-TestFile 'dupkeys.ini' "[display]`r`nWidth=1280`r`nwidth=1920`r`nHeight=720`r`nWIDTH=3840`r`n"
        $model = Gd-ReadConfig -Path $path
        Assert-Equal $model.Display.Width.Value 1280 'profile API first key wins'
        $plan = Get-GdSavePlan -Model $model
        $out = ConvertTo-GdIniText -Model $model -Plan $plan
        $count = ([regex]::Matches($out, '(?im)^\s*width\s*=')).Count
        Assert-Equal $count 1 'one active Width key'
        Assert-Match $out 'Width=1280' 'effective first value kept'
        $saved = New-TestFile 'dupkeys-saved.ini' $out
        $apiPath = Get-ApiCopy $saved
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 1280 'Win32 API value'
    }

    Invoke-Test 'zero-size pair valid; half-zero and overflow invalid; no write' {
        $path = New-TestFile 'sizes.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=100`r`nHeight=0`r`n"
        $model = Gd-ReadConfig -Path $path
        $messages = @($model.Validation.Errors | ForEach-Object { $_.Message }) -join '|'
        Assert-Match $messages 'must both be zero' 'half-zero rejected'
        Assert-True $model.Routing.Routes['main'].PairValid 'zero pair valid'
        Assert-True (-not $model.Routing.Routes['left'].PairValid) 'half-zero pair invalid'
        $before = Get-BytesKey ([System.IO.File]::ReadAllBytes($path))
        $threw = $false
        try { $null = Save-GdConfig -Model $model -Path $path -CreateBackup $true } catch { $threw = $true }
        Assert-True $threw 'save refused'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($path))) $before 'original unchanged'
    }

    Invoke-Test 'invalid numeric, overflow, fit, monitor and booleans are visible errors' {
        $path = New-TestFile 'invalid.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=bogus`r`n[output.right]`r`nEnabled=1`r`nMonitor=nonsense`r`nX=99999999999`r`nWidth=16385`r`nHeight=1`r`nFit=fill`r`n[display]`r`nAnimationTiming=7`r`nDiagnostics=yes`r`n"
        $model = Gd-ReadConfig -Path $path
        $messages = @($model.Validation.Errors | ForEach-Object { $_.Message }) -join '|'
        Assert-Match $messages 'MissingMonitor must be' 'missing policy'
        Assert-Match $messages 'Monitor must be' 'selector'
        Assert-Match $messages 'X ' 'X invalid'
        Assert-Match $messages 'Width must be between' 'Width range'
        Assert-Match $messages 'Fit must be' 'Fit'
        Assert-Match $messages 'AnimationTiming' 'AnimationTiming'
        Assert-Match $messages 'Diagnostics' 'Diagnostics bool'
        Assert-Equal $model.Routing.Routes['right'].X.Value 99999999999 'raw overflow not clamped'
        Assert-True (-not $model.Routing.Routes['right'].X.Valid) 'X invalid flag'
    }

    Invoke-Test 'missing saved monitor is an explicit choice, never silently primary' {
        $monitors = @(
            (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
            (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
        )
        $path = New-TestFile 'missing.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY9`r`nWidth=0`r`nHeight=0`r`n"
        $model = Gd-ReadConfig -Path $path
        $null = Update-GdModel -Model $model -Monitors $monitors
        $choices = Get-GdMonitorChoices -Monitors $monitors -SavedSelector '\\.\DISPLAY9' -AllowEmpty $false
        Assert-Equal $choices.Selected '\\.\DISPLAY9' 'saved unavailable selector selected'
        Assert-True (@($choices.Items | Where-Object { $_.Kind -eq 'unavailable' }).Count -eq 1) 'unavailable item present'
        $route = $model.View.Routes | Where-Object { $_.Key -eq 'main' }
        Assert-Equal $route.Issue 'MonitorMissing' 'route stays off'
        $model.Routing.MissingMonitor.Raw = 'primary'
        $model.Routing.MissingMonitor.Touched = $true
        $null = Update-GdModel -Model $model -Monitors $monitors
        $route = $model.View.Routes | Where-Object { $_.Key -eq 'main' }
        Assert-Equal $route.Issue 'PrimaryFallback' 'explicit primary fallback'
        Assert-Equal $route.Monitor.Device '\\.\DISPLAY1' 'fallback monitor'
    }

    Invoke-Test 'same monitor multiple outputs and negative origins' {
        $monitors = @((New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Ultrawide' -1920 -200 3000 1920 $true))
        $path = New-TestFile 'same-monitor.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.left]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=0`r`nY=0`r`nWidth=960`r`nHeight=1920`r`n[output.right]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=960`r`nY=0`r`nWidth=960`r`nHeight=1920`r`n[output.touch]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=-100`r`nY=-50`r`nWidth=800`r`nHeight=1280`r`n"
        $model = Gd-ReadConfig -Path $path
        $null = Update-GdModel -Model $model -Monitors $monitors
        Assert-Equal $model.View.RoutedCount 3 'three routed outputs on one monitor'
        $touch = $model.View.Routes | Where-Object { $_.Key -eq 'touch' }
        Assert-Equal $touch.Destination.Left (-2020) 'negative destination left'
        Assert-Equal $touch.Destination.Top (-250) 'negative destination top'
        $left = $model.View.Routes | Where-Object { $_.Key -eq 'left' }
        $right = $model.View.Routes | Where-Object { $_.Key -eq 'right' }
        Assert-Equal $left.Destination.Left (-1920) 'left destination uses the monitor origin'
        Assert-Equal $left.Destination.Width 960 'left destination width'
        Assert-Equal $right.Destination.Left (-960) 'right destination follows the left one'
        Assert-Equal $right.Destination.Width 960 'right destination width'
    }

    Invoke-Test 'stable saved monitor selector survives choices and save' {
        $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
        $savedSelector = '\\?\DISPLAY#AAA#1'
        $choices = Get-GdMonitorChoices -Monitors $monitors -SavedSelector $savedSelector
        Assert-Equal $choices.Selected $savedSelector 'target path selected exactly'
        $path = New-TestFile 'stable.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=$savedSelector`r`nWidth=0`r`nHeight=0`r`n"
        $model = Gd-ReadConfig -Path $path
        $plan = Get-GdSavePlan -Model $model
        Assert-Equal $plan.Sections['output.main']['Monitor'] $savedSelector 'saved selector written exactly'
        $null = Save-GdConfig -Model $model -Path $path -CreateBackup $true
        $reloaded = Gd-ReadConfig -Path $path
        Assert-Equal $reloaded.Routing.Routes['main'].Monitor.Value $savedSelector 'reload keeps selector'
        $apiPath = Get-ApiCopy $path
        Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.main', 'Monitor')) $savedSelector 'Win32 API keeps selector'
    }

    Invoke-Test 'all-off configuration is valid and informative' {
        $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
        $path = New-TestFile 'alloff.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=0`r`n[output.left]`r`nEnabled=0`r`n[output.right]`r`nEnabled=0`r`n[output.touch]`r`nEnabled=0`r`n"
        $model = Gd-ReadConfig -Path $path
        $null = Update-GdModel -Model $model -Monitors $monitors
        Assert-Equal $model.Validation.Notice 'alloff' 'all-off notice'
        Assert-Equal $model.Validation.Errors.Count 0 'all-off has no errors'
        $plan = Get-GdSavePlan -Model $model
        Assert-Equal $plan.Sections['outputs']['Enabled'] '1' 'routing stays enabled'
        Assert-Equal $plan.Sections['output.main']['Enabled'] '0' 'main stays off'
    }

    Invoke-Test 'a file appearing after a missing load is a conflict' {
        $path = Join-Path $script:TestDir 'appears.ini'
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
        $model = Gd-ReadConfig -Path $path
        Assert-True ($null -ne $model.Fingerprint) 'missing file has a fingerprint'
        Assert-True (-not $model.Fingerprint.Exists) 'fingerprint records missing'
        [System.IO.File]::WriteAllText($path, "[display]`r`nRefresh=120`r`n", [System.Text.Encoding]::ASCII)
        $before = Get-BytesKey ([System.IO.File]::ReadAllBytes($path))
        $threw = $false
        try { $null = Save-GdConfig -Model $model -Path $path -ExpectedFingerprint $model.Fingerprint } catch { $threw = $true }
        Assert-True $threw 'save reports conflict'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($path))) $before 'external file unchanged'
    }

    Invoke-Test 'save creates a missing target and backs up an existing one atomically' {
        $path = Join-Path $script:TestDir 'new-target.ini'
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
        $model = Gd-ReadConfig -Path $path
        $model.Display.Refresh.Raw = '144'
        $model.Display.Refresh.Touched = $true
        $result = Save-GdConfig -Model $model -Path $path -CreateBackup $true
        Assert-True (Test-Path -LiteralPath $path) 'file created'
        Assert-True ($null -eq $result.BackupPath) 'no backup for a new file'
        $apiPath = Get-ApiCopy $path
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 0)) 144 'Win32 API reads new value'
        Assert-Equal @(Get-ChildItem -LiteralPath $script:TestDir -Filter '*.tmp-*').Count 0 'no temporary file'
        $model2 = Gd-ReadConfig -Path $path
        $model2.Display.Refresh.Raw = '240'
        $model2.Display.Refresh.Touched = $true
        $result2 = Save-GdConfig -Model $model2 -Path $path -CreateBackup $true
        Assert-True ($null -ne $result2.BackupPath) 'backup for existing file'
        $apiPath2 = Get-ApiCopy $path
        Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'display', 'Refresh', 0)) 240 'updated value'
        $apiBackup = Get-ApiCopy $result2.BackupPath
        Assert-Equal ([GdTestIniApi]::GetInt($apiBackup, 'display', 'Refresh', 0)) 144 'backup keeps prior value'
    }

    Invoke-Test 'write failure keeps original and any recovery backup' {
        $path = New-TestFile 'readonly.ini' "[display]`r`nRefresh=120`r`n"
        $before = Get-BytesKey ([System.IO.File]::ReadAllBytes($path))
        $model = Gd-ReadConfig -Path $path
        $model.Display.Refresh.Raw = '144'
        $model.Display.Refresh.Touched = $true
        (Get-Item -LiteralPath $path).IsReadOnly = $true
        $threw = $false
        try { $null = Save-GdConfig -Model $model -Path $path -CreateBackup $true } catch { $threw = $true }
        (Get-Item -LiteralPath $path).IsReadOnly = $false
        Assert-True $threw 'read-only target fails'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($path))) $before 'original bytes unchanged'
        Assert-Equal @(Get-ChildItem -LiteralPath $script:TestDir -Filter '*.tmp-*').Count 0 'failure temp cleaned'
        foreach ($backup in @(Get-ChildItem -LiteralPath $script:TestDir -Filter 'readonly.ini.bak-*')) {
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($backup.FullName))) $before 'recovery backup is the original'
        }
    }

    Invoke-Test 'external edit is detected and not overwritten' {
        $path = New-TestFile 'conflict.ini' "[display]`r`nRefresh=120`r`n"
        $model = Gd-ReadConfig -Path $path
        [System.IO.File]::AppendAllText($path, "Width=1920`r`n", [System.Text.Encoding]::ASCII)
        $before = Get-BytesKey ([System.IO.File]::ReadAllBytes($path))
        $threw = $false
        try { $null = Save-GdConfig -Model $model -Path $path -ExpectedFingerprint $model.Fingerprint } catch { $threw = $true }
        Assert-True $threw 'conflict throws'
        Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($path))) $before 'external content unchanged'
    }

    Invoke-Test 'environment overrides are reported without modification' {
        $names = @('GDMOD_Outputs_Enabled', 'GDMOD_OutputMain_Monitor', 'GDMOD_OutputLeft_RenderLive2D', 'GDMOD_OutputRight_RenderLive2D', 'GDMOD_Refresh')
        $old = @{}
        foreach ($name in $names) { $old[$name] = [System.Environment]::GetEnvironmentVariable($name, 'Process') }
        try {
            [System.Environment]::SetEnvironmentVariable('GDMOD_Outputs_Enabled', '1', 'Process')
            [System.Environment]::SetEnvironmentVariable('GDMOD_OutputMain_Monitor', 'primary', 'Process')
            [System.Environment]::SetEnvironmentVariable('GDMOD_OutputLeft_RenderLive2D', '0', 'Process')
            [System.Environment]::SetEnvironmentVariable('GDMOD_OutputRight_RenderLive2D', '1', 'Process')
            [System.Environment]::SetEnvironmentVariable('GDMOD_Refresh', '144', 'Process')
            $items = @(Get-GdEnvironmentOverrides)
            Assert-True (@($items | Where-Object { $_.Name -eq 'GDMOD_Outputs_Enabled' }).Count -eq 1) 'routing override reported'
            Assert-True (@($items | Where-Object { $_.Name -eq 'GDMOD_OutputLeft_RenderLive2D' -and $_.Scope -eq 'Routing' }).Count -eq 1) 'left RenderLive2D override reported'
            Assert-True (@($items | Where-Object { $_.Name -eq 'GDMOD_OutputRight_RenderLive2D' }).Count -eq 1) 'right RenderLive2D override reported'
            Assert-Equal ([System.Environment]::GetEnvironmentVariable('GDMOD_Outputs_Enabled', 'Process')) '1' 'environment not modified'
        } finally {
            foreach ($name in $names) { [System.Environment]::SetEnvironmentVariable($name, $old[$name], 'Process') }
        }
    }

    Invoke-Test 'single physical monitor is a usable inventory' {
        $monitors = @(Get-GdMonitors)
        Assert-True ($monitors.Count -ge 1) 'this machine reports at least one monitor'
        $single = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#ONE#1' 'Only Panel' 0 0 1920 1080 $true))
        $choices = Get-GdMonitorChoices -Monitors $single -SavedSelector 'primary'
        Assert-True (@($choices.Items).Count -ge 2) 'primary plus one monitor choice'
        $path = New-TestFile 'single.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`n"
        $model = Gd-ReadConfig -Path $path
        $null = Update-GdModel -Model $model -Monitors $single
        Assert-Equal $model.View.RoutedCount 1 'single monitor route resolves'
    }

    if ($script:GuiLoaded) {
        Invoke-Test 'actual form: layout, captions, controls, save, reload and screenshots' {
            $ini = New-TestFile 'form.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=144`r`nAnimationTiming=2`r`nNoteSmoothing=1`r`nDiagnostics=0`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=0`r`nY=0`r`nWidth=960`r`nHeight=1920`r`nRenderLive2D=1`r`n[output.right]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=960`r`nY=0`r`nWidth=960`r`nHeight=1920`r`nRenderLive2D=1`r`n[output.touch]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY2`r`nX=-100`r`nY=-50`r`nWidth=800`r`nHeight=1280`r`nFit=stretch`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 250
            Assert-True $ctx.Controls.SaveButton.Visible 'Save button visible'
            Assert-True $ctx.Controls.SaveButton.Enabled 'Save button enabled'
            $savePoint = $ctx.Form.PointToClient($ctx.Controls.SaveButton.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True ($savePoint.X -ge 0 -and $savePoint.Y -ge 0) 'Save button origin inside form client'
            Assert-True (($savePoint.X + $ctx.Controls.SaveButton.Width) -le $ctx.Form.ClientSize.Width) 'Save button not clipped at right'
            Assert-True (($savePoint.Y + $ctx.Controls.SaveButton.Height) -le $ctx.Form.ClientSize.Height) 'Save button not clipped at bottom'
            Assert-True (-not $ctx.Controls.ContainsKey('Preview')) 'desktop preview control is gone'
            Assert-True (-not $ctx.Controls.ContainsKey('PreviewBitmap')) 'desktop preview bitmap state is gone'
            Assert-Equal @(Get-TestControlsByAccessibleName -Parent $ctx.Form -Name 'Scaled desktop preview').Count 0 'no preview surface is left in the form'
            Assert-True ($ctx.Controls.OutputTab.AutoScroll) 'small window uses scrollable single-column output page'
            # New layout: main resolution lives in the main card, side Live2D
            # switches in the side cards and legacy disables in Output layout.
            $mainUi = $ctx.RouteUi['main']
            $leftUi = $ctx.RouteUi['left']
            $rightUi = $ctx.RouteUi['right']
            Assert-True ($ctx.Controls.Resolution.Parent.Parent.Parent -eq $mainUi.Card) 'main resolution is inside the main card'
            Assert-True ($ctx.Controls.Refresh.Parent.Parent.Parent -eq $mainUi.Card) 'refresh rate is inside the main card'
            Assert-True ($ctx.Controls.AnimationTiming.Parent.Parent.Parent -eq $mainUi.Card) 'animation timing is inside the main card'
            Assert-True ($ctx.Controls.NoteSmoothing.Parent.Parent.Parent -eq $mainUi.Card) 'note smoothing is inside the main card'
            Assert-Equal $ctx.Controls.AnimationLabel.Text 'Animation timing' 'animation timing uses a human-friendly label'
            Assert-Equal @(Get-TestControlsByAccessibleName -Parent $ctx.Form -Name 'Refresh rate in hertz').Count 1 'exactly one refresh control'
            Assert-Equal @(Get-TestControlsByAccessibleName -Parent $ctx.Form -Name 'Animation timing correction level').Count 1 'exactly one animation timing control'
            Assert-Equal @(Get-TestControlsByAccessibleName -Parent $ctx.Form -Name 'Note smoothing').Count 1 'exactly one note smoothing control'
            Assert-True (-not $ctx.Controls.Tabs.TabPages[1].Contains($ctx.Controls.Resolution)) 'Other settings does not host the resolution combo'
            Assert-True (-not $ctx.Controls.Tabs.TabPages[1].Contains($ctx.Controls.Refresh)) 'Other settings does not host refresh'
            Assert-True (-not $ctx.Controls.Tabs.TabPages[1].Contains($ctx.Controls.AnimationTiming)) 'Other settings does not host animation timing'
            Assert-True (-not $ctx.Controls.Tabs.TabPages[1].Contains($ctx.Controls.NoteSmoothing)) 'Other settings does not host note smoothing'
            Assert-True ($leftUi.RenderLive2D.Parent.Parent.Parent -eq $leftUi.Card) 'left Render Live2D is inside the left card'
            Assert-True ($rightUi.RenderLive2D.Parent.Parent.Parent -eq $rightUi.Card) 'right Render Live2D is inside the right card'
            Assert-True ($leftUi.Card.Contains($leftUi.RenderLive2D)) 'left card owns the checkbox'
            Assert-True (-not $leftUi.Card.Contains($ctx.Controls.DisableLive2D)) 'legacy disable is not in a route card'
            Assert-True (-not $mainUi.Card.Contains($ctx.Controls.DisableLive2D)) 'legacy disable is not duplicated in the main card'
            Assert-True ($ctx.Controls.OutputTab.Contains($ctx.Controls.DisableLive2D)) 'legacy disable lives in Output layout'
            Assert-True ($ctx.Controls.OutputTab.Contains($ctx.Controls.DisableSideCompositing)) 'legacy side disable lives in Output layout'
            Assert-True (-not $ctx.Controls.Tabs.TabPages[1].Contains($ctx.Controls.DisableLive2D)) 'Other settings does not host legacy disables'
            Assert-Equal $ctx.Controls.Tabs.TabPages[0].Text 'Output layout' 'output tab title'
            Assert-Equal $ctx.Controls.Tabs.TabPages[1].Text 'Other settings' 'other settings tab title'
            Assert-True $ctx.Controls.Resolution.Enabled 'main resolution usable in routed mode'
            Assert-Equal $leftUi.RenderLive2D.Text 'Render Live2D characters' 'positive side checkbox caption'
            Assert-True $leftUi.RenderLive2D.Checked 'side checkbox shows the saved value'
            Assert-True $leftUi.RenderLive2D.Enabled 'enabled side checkbox is editable'
            Assert-True (-not $ctx.Controls.DisableLive2D.Visible) 'game-windows group is collapsed in custom layout'
            Assert-True (-not $ctx.Controls.DisableLive2D.Enabled) 'hidden game-window toggle is not editable'
            Assert-Equal $ctx.Controls.LegacyGroup.Text 'Game windows' 'game-windows section caption'
            # Monitor management mode replaces the old Enable routing checkbox.
            Assert-Equal (Get-TestModeValue $ctx) '1' 'custom layout is the saved mode'
            Assert-Equal $ctx.Controls.ModeCombo.SelectedItem.Label 'Custom layout' 'mode dropdown caption'
            Assert-Equal @($ctx.Controls.ModeCombo.Items | Where-Object { [string]$_.Kind -ne 'invalid' }).Count 2 'mode dropdown offers exactly two modes'
            Assert-True ($ctx.ControlMap['routing.enabled'] -eq $ctx.Controls.ModeCombo) 'mode validation targets the dropdown'
            Assert-True (-not $ctx.Controls.ContainsKey('ModeBadge')) 'the redundant mode badge is gone'
            Assert-True (-not $ctx.Controls.ContainsKey('MasterExplanation')) 'the mode explanation paragraph is gone'
            Assert-ComboTextFits -Combo $ctx.Controls.ModeCombo -Name 'monitor management mode'
            $modePoint = $ctx.Controls.ModeCombo.Parent.PointToClient($ctx.Controls.ModeCombo.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True (($modePoint.X + $ctx.Controls.ModeCombo.Width) -le $ctx.Controls.ModeCombo.Parent.ClientSize.Width) 'mode dropdown not clipped by its row'
            # Routine descriptive captions are removed, not merely hidden: no
            # tiny helper labels remain and each card row is a real control.
            $tinyLabels = @(Get-TestDescendants -Parent $ctx.Form | Where-Object { $_ -is [System.Windows.Forms.Label] -and $_.Font.Size -le 8.1 })
            Assert-Equal $tinyLabels.Count 0 ('descriptive captions remain: ' + (($tinyLabels | ForEach-Object { $_.Text }) -join '; '))
            foreach ($removedKey in @('ResolutionHint', 'RefreshHint', 'AnimationHint', 'SmoothingHint', 'RenderLive2DHint', 'RenderLive2DStatus', 'NotesLabel', 'RestoreDefaultsHint', 'DiagnosticsHint')) {
                Assert-True (-not $ctx.Controls.ContainsKey($removedKey)) "$removedKey is gone"
            }
            foreach ($routeUi in @($mainUi, $leftUi, $rightUi, $ctx.RouteUi['touch'])) {
                foreach ($removedKey in @('Description', 'GeometryHint')) {
                    Assert-True (-not $routeUi.ContainsKey($removedKey)) "$removedKey is gone from route cards"
                }
            }
            Assert-Equal @(Get-TestVisibleRows -Table $mainUi.Inner).Count 9 'main card keeps only its real control rows'
            Assert-Equal @(Get-TestVisibleRows -Table $leftUi.Inner).Count 6 'side card keeps only its real control rows'
            # Every route card must contain its complete body, including the Fit row.
            foreach ($definition in $script:GdRoleDefinitions) {
                $cardUi = $ctx.RouteUi[$definition.Key]
                $deepest = Get-TestMaxBottom -Parent $cardUi.Card
                Assert-True ($deepest -le $cardUi.Card.ClientSize.Height) ("descendant clipped in $($definition.Key) card: deepest=$deepest height=$($cardUi.Card.ClientSize.Height)")
                $fitPoint = $cardUi.Card.PointToClient($cardUi.FitCombo.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True (($fitPoint.Y + $cardUi.FitCombo.Height) -le $cardUi.Card.ClientSize.Height) ("Fit combo clipped in $($definition.Key) card")
                Assert-True ($cardUi.FitCombo.Visible -and $cardUi.FitCombo.Enabled) ("Fit combo not usable in $($definition.Key) card")
                foreach ($box in @($cardUi.XText, $cardUi.YText, $cardUi.WidthText, $cardUi.HeightText)) {
                    Assert-True ($box.Width -ge 90) ("numeric box too narrow: $($box.Width)")
                    Assert-True ($box.Font.Size -le 9.5 -and -not $box.Font.Bold) 'numeric boxes use normal body font'
                }
                if ($cardUi.HasResolution) {
                    Assert-True ($ctx.Controls.Resolution.Parent.Contains($ctx.Controls.Resolution)) 'resolution row holds the combo'
                    Assert-True (($cardUi.ResolutionCombo.Width) -le $cardUi.Card.ClientSize.Width) 'resolution combo fits the card'
                }
                if ($null -ne $cardUi.RenderLive2D) {
                    $livePoint = $cardUi.Card.PointToClient($cardUi.RenderLive2D.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                    Assert-True (($livePoint.Y + $cardUi.RenderLive2D.Height) -le $cardUi.Card.ClientSize.Height) 'Live2D switch inside the card'
                }
            }
            # Caption clearance for rendering groups and route cards.
            $groupBoxes = New-Object System.Collections.ArrayList
            $walk = $null
            $walk = {
                param($parent)
                foreach ($child in $parent.Controls) {
                    if ($child -is [System.Windows.Forms.GroupBox]) { [void]$groupBoxes.Add($child) }
                    & $walk $child
                }
            }
            & $walk $ctx.Form
            foreach ($group in $groupBoxes) {
                if ($group.Controls.Count -gt 0) {
                    Assert-True ($group.Controls[0].Top -ge ($group.Font.Height + 2)) "caption not covered: $($group.Text) childTop=$($group.Controls[0].Top) font=$($group.Font.Height)"
                }
            }
            # Horizontal clipping check for leaf controls.
            $clipProblems = New-Object System.Collections.ArrayList
            $checkClip = $null
            $checkClip = {
                param($parent)
                foreach ($child in $parent.Controls) {
                    if (-not $child.Visible) { continue }
                    if ($child -is [System.Windows.Forms.FlowLayoutPanel] -or $child -is [System.Windows.Forms.TableLayoutPanel] -or $child -is [System.Windows.Forms.Panel] -or $child -is [System.Windows.Forms.GroupBox] -or $child -is [System.Windows.Forms.TabPage]) {
                        & $checkClip $child
                    } else {
                        if ($child.Right -gt ($parent.ClientSize.Width + 2)) { [void]$clipProblems.Add(("{0} '{1}' right={2} parent={3}" -f $child.GetType().Name, $child.Text, $child.Right, $parent.ClientSize.Width)) }
                    }
                }
            }
            & $checkClip $ctx.Form
            Assert-Equal $clipProblems.Count 0 ("horizontal clipping: " + ($clipProblems -join '; '))
            # Exercise Save through the real button handler.
            $mainUi = $ctx.RouteUi['main']
            $mainUi.EnabledCheck.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['main'].Enabled.Value $false 'checkbox updates model'
            Assert-True $ctx.Dirty 'dirty after edit'
            $mainUi.EnabledCheck.Checked = $true
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.Resolution.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.Width.Value 1280 'resolution combo updates model width'
            Assert-Equal $ctx.Model.Display.Height.Value 720 'resolution combo updates model height'
            $ctx.RouteUi['main'].XText.Text = '-100'
            $ctx.RouteUi['main'].YText.Text = '-50'
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['main'].X.Value -100 'X text updates model'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            Assert-True (-not $ctx.Dirty) 'saved form is clean'
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 0)) 144 'GUI saved display refresh'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 1280 'GUI saved main width'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Height', 0)) 720 'GUI saved main height'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'X', 0)) -100 'GUI saved negative X'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Y', 0)) -50 'GUI saved negative Y'
            Assert-True (@(Get-ChildItem -LiteralPath (Split-Path $ini) -Filter '*.bak-*').Count -ge 1) 'GUI made a backup'
            # Reload through the real button.
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['main'].X.Value -100 'reload sees saved X'
            # The moved main-screen settings live on the Output layout page.
            $ctx.Controls.Tabs.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Controls.Tabs.SelectedTab.Text 'Output layout' 'output tab selected for the main settings'
            Assert-True ($ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.Refresh)) 'output tab hosts refresh'
            Assert-True ($ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.AnimationTiming)) 'output tab hosts animation timing'
            Assert-True ($ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.NoteSmoothing)) 'output tab hosts note smoothing'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.Diagnostics)) 'output tab does not host diagnostics'
            $ctx.Controls.Refresh.Text = '120'
            $ctx.Controls.AnimationTiming.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.Refresh.Value 120 'refresh text model'
            Assert-Equal $ctx.Model.Display.AnimationTiming.Value 1 'animation combo model'
            # These handlers must target the model reloaded above, not the
            # objects captured when the form was built.
            $noteWas = [bool]$ctx.Controls.NoteSmoothing.Checked
            $ctx.Controls.NoteSmoothing.Checked = -not $noteWas
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.NoteSmoothing.Value (-not $noteWas) 'note smoothing edits the current model after reload'
            $ctx.Controls.NoteSmoothing.Checked = $noteWas
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.NoteSmoothing.Value $noteWas 'note smoothing restored'
            $ctx.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Controls.Tabs.SelectedTab.Text 'Other settings' 'other settings tab selected'
            Assert-True ($ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.Diagnostics)) 'Other settings hosts diagnostics'
            Assert-True ($ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.RestoreRenderingDefaults)) 'Other settings hosts restore'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.Refresh)) 'Other settings does not host refresh'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.AnimationTiming)) 'Other settings does not host animation timing'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.NoteSmoothing)) 'Other settings does not host note smoothing'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.Resolution)) 'Other settings does not host resolution'
            $diagWas = [bool]$ctx.Controls.Diagnostics.Checked
            $ctx.Controls.Diagnostics.Checked = -not $diagWas
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.Diagnostics.Value (-not $diagWas) 'diagnostics edits the current model after reload'
            $ctx.Controls.Diagnostics.Checked = $diagWas
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.Diagnostics.Value $diagWas 'diagnostics restored'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 1280 'Win32 reads saved Width'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'AnimationTiming', 0)) 1 'Win32 reads saved AnimationTiming'
            # The Game windows group exists only in Game controlled mode and
            # must leave no blank band in the header when it is hidden.
            $ctx.Controls.Tabs.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            $routedHeaderHeight = $ctx.Controls.RoutingPanel.Height
            $routedContentTop = $ctx.Controls.ContentLayout.Top
            Assert-True (-not $ctx.Controls.LegacyGroup.Visible) 'game-windows group hidden in custom layout'
            Assert-True ((Get-TestHeaderGap -Context $ctx) -ge 0 -and (Get-TestHeaderGap -Context $ctx) -le 12) 'custom layout header has no blank band'
            Select-TestMode -Context $ctx -Value '0'
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal (Get-TestModeValue $ctx) '0' 'game controlled mode selected'
            Assert-True (-not $ctx.Model.Routing.Enabled.Value) 'game controlled mode writes the model'
            Assert-True $ctx.Controls.LegacyGroup.Visible 'game-windows group shown in game controlled mode'
            Assert-True ($ctx.Controls.LegacyGroup.ClientSize.Height -gt $ctx.Controls.LegacyGroup.Font.Height) 'game-windows group has a body'
            Assert-True ($ctx.Controls.LegacyGroup.Controls[0].Top -ge ($ctx.Controls.LegacyGroup.Font.Height + 2)) 'game-windows caption has clearance'
            Assert-True ($ctx.Controls.DisableLive2D.Enabled) 'game-window Live2D toggle usable'
            Assert-True ($ctx.Controls.DisableSideCompositing.Enabled) 'game-window side toggle usable'
            Assert-True ($ctx.Controls.RoutingPanel.Height -gt ($routedHeaderHeight + 40)) 'game windows group grows the header'
            Assert-True ($ctx.Controls.ContentLayout.Top -gt $routedContentTop) 'game windows group pushes content down instead of overlapping'
            Assert-True $ctx.Controls.Resolution.Enabled 'main resolution stays editable in game controlled mode'
            Assert-True $ctx.Controls.Refresh.Enabled 'refresh stays editable in game controlled mode'
            Assert-True $ctx.Controls.AnimationTiming.Enabled 'animation timing stays editable in game controlled mode'
            Assert-True $ctx.Controls.NoteSmoothing.Enabled 'note smoothing stays editable in game controlled mode'
            Assert-True $ctx.RouteUi['main'].Card.Enabled 'main card stays available for the resolution'
            Assert-True (-not $ctx.RouteUi['left'].Card.Enabled) 'side route cards stay disabled in game controlled mode'
            Assert-True (-not $ctx.RouteUi['left'].RenderLive2D.Enabled) 'side Live2D preference is inactive in game controlled mode'
            Assert-True $ctx.Controls.DisableLive2D.Checked 'game-window toggle shows the saved value'
            $ctx.Controls.DisableLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.DisableLive2D.Value $false 'game-window toggle updates the model'
            $ctx.Controls.DisableLive2D.Checked = $true
            [System.Windows.Forms.Application]::DoEvents()
            Select-TestMode -Context $ctx -Value '1'
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Controls.LegacyGroup.Visible) 'game-windows group collapses again'
            Assert-True ([System.Math]::Abs($ctx.Controls.RoutingPanel.Height - $routedHeaderHeight) -le 2) 'custom layout header returns without a blank band'
            Assert-True ([System.Math]::Abs($ctx.Controls.ContentLayout.Top - $routedContentTop) -le 2) 'routed layout returns without a gap'
            # Main render resolution stays usable and unchanged when the main
            # route itself is off; turning an output off is not a value edit.
            $mainUi.EnabledCheck.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True $ctx.Controls.Resolution.Enabled 'resolution stays usable with the main output off'
            Assert-True $ctx.Controls.Refresh.Enabled 'refresh stays usable with the main output off'
            Assert-True $ctx.Controls.AnimationTiming.Enabled 'animation timing stays usable with the main output off'
            Assert-True $ctx.Controls.NoteSmoothing.Enabled 'note smoothing stays usable with the main output off'
            Assert-Equal $ctx.Model.Display.Width.Value 1280 'main-off does not change the saved render width'
            Assert-Equal $ctx.Model.Display.Height.Value 720 'main-off does not change the saved render height'
            $mainUi.EnabledCheck.Checked = $true
            [System.Windows.Forms.Application]::DoEvents()
            # Wide layout: 1600x1000 uses two card columns, keeps the full
            # content width (no reserved preview column) and clips nothing.
            $ctx.Form.Size = New-Object System.Drawing.Size(1600, 1000)
            [System.Windows.Forms.Application]::DoEvents()
            Update-GdOutputWidths -Context $ctx
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 200
            Assert-True (-not $ctx.SingleColumn) '1600x1000 uses the wide card layout'
            Assert-True ($ctx.Controls.CardsHost.Width -ge ($ctx.Controls.ContentLayout.ClientSize.Width - 16)) 'wide layout gives the cards the full content width'
            Assert-True $ctx.Controls.CardsHost.AutoScroll 'wide card column scrolls on its own'
            Assert-True ($ctx.RouteUi['left'].Card.Left -gt $ctx.RouteUi['main'].Card.Left) 'wide layout uses two card columns'
            Assert-True (-not $ctx.Controls.ContainsKey('Preview')) 'wide layout has no preview control'
            foreach ($definition in $script:GdRoleDefinitions) {
                $cardUi = $ctx.RouteUi[$definition.Key]
                $deepest = Get-TestMaxBottom -Parent $cardUi.Card
                Assert-True ($deepest -le $cardUi.Card.ClientSize.Height) ("wide descendant clipped in $($definition.Key) card: deepest=$deepest height=$($cardUi.Card.ClientSize.Height)")
                $fitPoint = $cardUi.Card.PointToClient($cardUi.FitCombo.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True (($fitPoint.Y + $cardUi.FitCombo.Height) -le $cardUi.Card.ClientSize.Height) ("wide Fit combo clipped in $($definition.Key) card")
            }
            $wideCard = $ctx.RouteUi['main'].Card
            foreach ($movedControl in @($ctx.Controls.Refresh, $ctx.Controls.AnimationTiming, $ctx.Controls.NoteSmoothing)) {
                $movedPoint = $wideCard.PointToClient($movedControl.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True ($movedPoint.X -ge 0 -and ($movedPoint.X + $movedControl.Width) -le $wideCard.ClientSize.Width) 'wide moved control fits the main card'
            }
            Assert-ComboTextFits -Combo $ctx.Controls.AnimationTiming -Name 'wide animation timing'
            $saveWide = $ctx.Form.PointToClient($ctx.Controls.SaveButton.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True (($saveWide.X + $ctx.Controls.SaveButton.Width) -le $ctx.Form.ClientSize.Width) 'wide layout keeps the save bar inside the width'
            Assert-True (($saveWide.Y + $ctx.Controls.SaveButton.Height) -le $ctx.Form.ClientSize.Height) 'wide layout keeps the save bar inside the height'
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-wide.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-wide.png') -Name 'config-gui-wide.png'
            # Tall layout: every card body, including Fit, must be reachable and usable.
            $ctx.Controls.Tabs.SelectedIndex = 0
            $ctx.Controls.OutputTab.AutoScrollPosition = New-Object System.Drawing.Point(0, 0)
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 1950)
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 250
            Assert-True (-not $ctx.Controls.ContainsKey('PreviewPanel')) 'tall layout has no preview panel'
            Assert-True ($ctx.Controls.CardsHost.Width -ge ($ctx.Controls.ContentLayout.ClientSize.Width - 16)) 'tall layout gives the cards the full content width'
            Assert-Equal @(Get-TestControlsByAccessibleName -Parent $ctx.Form -Name 'Scaled desktop preview').Count 0 'tall layout has no preview surface'
            $leftView = $ctx.Model.View.Routes | Where-Object { $_.Key -eq 'left' }
            Assert-True ($null -ne $leftView.Content) 'contain content rectangle exists'
            Assert-True (($leftView.Content.Bottom - $leftView.Content.Top) -lt $leftView.Destination.Height) 'contain route has letterbox content'
            $mainUi = $ctx.RouteUi['main']
            foreach ($numericBox in @($mainUi.XText, $mainUi.YText, $mainUi.WidthText, $mainUi.HeightText)) {
                $needed = [System.Windows.Forms.TextRenderer]::MeasureText('-65536', $numericBox.Font).Width
                Assert-True (($numericBox.ClientSize.Width - 8) -ge $needed) 'numeric box holds -65536'
            }
            $fitPoint = $ctx.Form.PointToClient($mainUi.FitCombo.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            $fitInCard = $mainUi.Card.PointToClient($mainUi.FitCombo.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True ($fitPoint.Y -ge 0 -and ($fitPoint.Y + $mainUi.FitCombo.Height) -le $ctx.Form.ClientSize.Height) 'Fit combo inside visible form'
            Assert-True ($fitInCard.Y -ge 0 -and ($fitInCard.Y + $mainUi.FitCombo.Height) -le $mainUi.Card.ClientSize.Height) 'Fit combo inside card body'
            $stretchIndex = -1
            for ($i = 0; $i -lt $mainUi.FitCombo.Items.Count; $i++) {
                if ([string]$mainUi.FitCombo.Items[$i].Value -eq 'stretch') { $stretchIndex = $i; break }
            }
            Assert-True ($stretchIndex -ge 0) 'stretch fit choice exists'
            $mainUi.FitCombo.SelectedIndex = $stretchIndex
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['main'].Fit.Value 'stretch' 'Fit combo updates model'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            $apiFit = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::Get($apiFit, 'output.main', 'Fit')) 'stretch' 'Win32 reads saved Fit'
            # Screenshot the actual top, the moved main settings, the cards and
            # the Other settings page. The routing panel fills the top of a
            # 1280x720 window, so scroll the page to the main card first.
            $ctx.Controls.Tabs.SelectedIndex = 0
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-top.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-top.png') -Name 'config-gui-top.png'
            $scroll = [int](-$ctx.Controls.OutputTab.AutoScrollPosition.Y)
            $resolutionInTab = $ctx.Controls.OutputTab.PointToClient($ctx.Controls.Resolution.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            $ctx.Controls.OutputTab.AutoScrollPosition = New-Object System.Drawing.Point(0, [System.Math]::Max(0, $scroll + $resolutionInTab.Y - 8))
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 150
            foreach ($movedControl in @($ctx.Controls.Resolution, $ctx.Controls.Refresh, $ctx.Controls.AnimationTiming, $ctx.Controls.NoteSmoothing)) {
                $movedPoint = $ctx.Controls.OutputTab.PointToClient($movedControl.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True ($movedPoint.Y -ge 0 -and ($movedPoint.Y + $movedControl.Height) -le $ctx.Controls.OutputTab.ClientSize.Height) 'moved main-screen control visible together'
            }
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-main-settings.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-main-settings.png') -Name 'config-gui-main-settings.png'
            $ctx.Controls.OutputTab.AutoScrollPosition = New-Object System.Drawing.Point(0, 0)
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 1950)
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 200
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-cards.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-cards.png') -Name 'config-gui-cards.png'
            $ctx.Controls.Tabs.SelectedIndex = 1
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 1500)
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 200
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-other-settings.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-other-settings.png') -Name 'config-gui-other-settings.png'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: side Render Live2D saves independently and survives reload' {
            $ini = New-TestFile 'form-live2d.ini' "[display]`r`nRefresh=120`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nWidth=0`r`nHeight=0`r`nRenderLive2D=1`r`n[output.right]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nWidth=0`r`nHeight=0`r`nRenderLive2D=1`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            $leftUi = $ctx.RouteUi['left']
            $rightUi = $ctx.RouteUi['right']
            Assert-True $leftUi.RenderLive2D.Checked 'left starts checked'
            Assert-True $rightUi.RenderLive2D.Checked 'right starts checked'
            $leftUi.RenderLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['left'].RenderLive2D.Value $false 'left checkbox updates only the left key'
            Assert-Equal $ctx.Model.Routing.Routes['right'].RenderLive2D.Value $true 'right value is untouched'
            Assert-True $rightUi.RenderLive2D.Checked 'right checkbox still checked'
            Assert-True $ctx.Dirty 'side change marks the form dirty'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'RenderLive2D', 1)) 0 'Win32 reads left 0'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'RenderLive2D', 0)) 1 'Win32 reads right 1'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.RouteUi['left'].RenderLive2D.Checked) 'reload keeps left unchecked'
            Assert-True $ctx.RouteUi['right'].RenderLive2D.Checked 'reload keeps right checked'
            $ctx.RouteUi['right'].RenderLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            $apiPath2 = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'output.left', 'RenderLive2D', 1)) 0 'left stays 0'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'output.right', 'RenderLive2D', 1)) 0 'right saved 0 separately'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.RouteUi['left'].RenderLive2D.Checked) 'reload left 0'
            Assert-True (-not $ctx.RouteUi['right'].RenderLive2D.Checked) 'reload right 0'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: side Render Live2D is editable while both outputs are off' {
            # Both side outputs are off, so the character preference must still
            # be editable: the user asked to store RenderLive2D=0 without
            # opening (or ever presenting) either side.
            $ini = New-TestFile 'form-live2d-off.ini' "[display]`r`nRefresh=120`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY2`r`nX=10`r`nY=20`r`nWidth=960`r`nHeight=1920`r`nRenderLive2D=1`r`n[output.right]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY1`r`nX=0`r`nY=0`r`nWidth=800`r`nHeight=1280`r`nRenderLive2D=1`r`n[output.touch]`r`nEnabled=0`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal (Get-TestModeValue $ctx) '1' 'both-off fixture is in custom layout'
            $leftUi = $ctx.RouteUi['left']
            $rightUi = $ctx.RouteUi['right']
            Assert-True $leftUi.Card.Enabled 'left card is available in custom layout'
            Assert-True $leftUi.RenderLive2D.Enabled 'left Live2D is editable while its output is off'
            Assert-True $rightUi.RenderLive2D.Enabled 'right Live2D is editable while its output is off'
            Assert-True $leftUi.RenderLive2D.Checked 'left shows the saved 1'
            Assert-True $rightUi.RenderLive2D.Checked 'right shows the saved 1'
            $layoutBefore = @{
                LeftMonitor = $ctx.Model.Routing.Routes['left'].Monitor.Value
                LeftX = $ctx.Model.Routing.Routes['left'].X.Value
                LeftY = $ctx.Model.Routing.Routes['left'].Y.Value
                LeftWidth = $ctx.Model.Routing.Routes['left'].Width.Value
                LeftHeight = $ctx.Model.Routing.Routes['left'].Height.Value
                RightMonitor = $ctx.Model.Routing.Routes['right'].Monitor.Value
                RightWidth = $ctx.Model.Routing.Routes['right'].Width.Value
                RightHeight = $ctx.Model.Routing.Routes['right'].Height.Value
            }
            $rightUi.RenderLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['right'].RenderLive2D.Value $false 'right preference saved off'
            Assert-Equal $ctx.Model.Routing.Routes['left'].RenderLive2D.Value $true 'left preference is untouched'
            Assert-True (-not $ctx.Model.Routing.Routes['right'].Enabled.Value) 'right output never turns on'
            Assert-True (-not $ctx.Model.Routing.Routes['left'].Enabled.Value) 'left output never turns on'
            Assert-True $ctx.Model.Routing.Routes['main'].Enabled.Value 'main output is unaffected'
            Assert-True $ctx.Model.Display.DisableLive2D.Value 'game-window Live2D flag is untouched'
            Assert-True $ctx.Model.Display.DisableSideCompositing.Value 'game-window side flag is untouched'
            $leftUi.RenderLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Routing.Routes['left'].RenderLive2D.Value $false 'left preference saved off independently'
            Assert-Equal $ctx.Model.Routing.Routes['right'].RenderLive2D.Value $false 'right preference stays off'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Monitor.Value $layoutBefore.LeftMonitor 'left monitor unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['left'].X.Value $layoutBefore.LeftX 'left X unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Y.Value $layoutBefore.LeftY 'left Y unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Width.Value $layoutBefore.LeftWidth 'left width unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Height.Value $layoutBefore.LeftHeight 'left height unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['right'].Monitor.Value $layoutBefore.RightMonitor 'right monitor unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['right'].Width.Value $layoutBefore.RightWidth 'right width unchanged'
            Assert-Equal $ctx.Model.Routing.Routes['right'].Height.Value $layoutBefore.RightHeight 'right height unchanged'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'outputs', 'Enabled', 0)) 1 'Win32 keeps custom layout'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'Enabled', 1)) 0 'Win32 reads left still off'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'Enabled', 1)) 0 'Win32 reads right still off'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'RenderLive2D', 1)) 0 'Win32 reads left RenderLive2D 0'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'RenderLive2D', 1)) 0 'Win32 reads right RenderLive2D 0'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'X', 0)) 10 'left geometry kept while off'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableLive2D', 0)) 1 'game-window flag kept'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.RouteUi['left'].RenderLive2D.Checked) 'reload keeps left unchecked'
            Assert-True (-not $ctx.RouteUi['right'].RenderLive2D.Checked) 'reload keeps right unchecked'
            Assert-True $ctx.RouteUi['left'].RenderLive2D.Enabled 'left Live2D stays editable after reload'
            Assert-True $ctx.RouteUi['right'].RenderLive2D.Enabled 'right Live2D stays editable after reload'
            # Enabling one output after reload must keep the saved preference
            # and must not touch the opposite side; the handler writes to the
            # model replaced by Reload.
            $modelBeforeReload = $ctx.Model
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx.Model -ne $modelBeforeReload) 'reload replaced the model'
            $ctx.RouteUi['left'].EnabledCheck.Checked = $true
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True $ctx.Model.Routing.Routes['left'].Enabled.Value 'left output enabled after reload'
            Assert-Equal $ctx.Model.Routing.Routes['left'].RenderLive2D.Value $false 'enabling the output does not turn Live2D back on'
            Assert-True (-not $ctx.Model.Routing.Routes['right'].Enabled.Value) 'opposite output stays off'
            Assert-Equal $ctx.Model.Routing.Routes['right'].RenderLive2D.Value $false 'opposite preference stays off'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            $apiPath2 = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'output.left', 'Enabled', 0)) 1 'Win32 reads left on'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'output.left', 'RenderLive2D', 1)) 0 'left keeps RenderLive2D 0'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'output.right', 'Enabled', 1)) 0 'right stays off'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath2, 'output.right', 'RenderLive2D', 1)) 0 'right keeps RenderLive2D 0'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: monitor management mode keeps layout values and rejects an invalid saved master' {
            $ini = New-TestFile 'form-mode.ini' "[display]`r`nRefresh=120`r`nDisableLive2D=0`r`nDisableSideCompositing=0`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=primary`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=10`r`nY=20`r`nWidth=960`r`nHeight=1920`r`nFit=stretch`r`nRenderLive2D=0`r`n[output.right]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY2`r`nWidth=0`r`nHeight=0`r`nRenderLive2D=1`r`n[output.touch]`r`nEnabled=0`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal (Get-TestModeValue $ctx) '1' 'custom layout selected from the saved master'
            Assert-True ($ctx.ControlMap['routing.enabled'] -eq $ctx.Controls.ModeCombo) 'mode validation map points at the dropdown'
            Assert-Equal @($ctx.Controls.ModeCombo.Items | Where-Object { [string]$_.Kind -ne 'invalid' }).Count 2 'exactly two normal modes'
            Assert-Equal @($ctx.Controls.ModeCombo.Items | Where-Object { [string]$_.Kind -eq 'invalid' }).Count 0 'valid master has no invalid entry'
            Assert-True $ctx.Controls.MissingPolicy.Enabled 'missing-monitor policy is active in custom layout'
            Assert-True (-not $ctx.Controls.LegacyGroup.Visible) 'game-windows group hidden in custom layout'
            $before = @{
                LeftEnabled = $ctx.Model.Routing.Routes['left'].Enabled.Value
                LeftMonitor = $ctx.Model.Routing.Routes['left'].Monitor.Value
                LeftX = $ctx.Model.Routing.Routes['left'].X.Value
                LeftY = $ctx.Model.Routing.Routes['left'].Y.Value
                LeftWidth = $ctx.Model.Routing.Routes['left'].Width.Value
                LeftHeight = $ctx.Model.Routing.Routes['left'].Height.Value
                LeftFit = $ctx.Model.Routing.Routes['left'].Fit.Value
                LeftLive2D = $ctx.Model.Routing.Routes['left'].RenderLive2D.Value
                RightEnabled = $ctx.Model.Routing.Routes['right'].Enabled.Value
                RightLive2D = $ctx.Model.Routing.Routes['right'].RenderLive2D.Value
                Missing = $ctx.Model.Routing.MissingMonitor.Value
            }
            Select-TestMode -Context $ctx -Value '0'
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Model.Routing.Enabled.Value) 'game controlled maps to Enabled=0'
            Assert-True $ctx.Dirty 'switching the mode marks the form dirty'
            Assert-True (-not $ctx.Controls.MissingPolicy.Enabled) 'missing-monitor policy is inactive in game controlled mode'
            Assert-True $ctx.Controls.LegacyGroup.Visible 'game-windows group is shown in game controlled mode'
            Assert-True (-not $ctx.RouteUi['left'].Card.Enabled) 'left card inactive in game controlled mode'
            Assert-True (-not $ctx.RouteUi['left'].RenderLive2D.Enabled) 'left Live2D inactive in game controlled mode'
            Assert-True $ctx.Controls.Resolution.Enabled 'main resolution stays editable'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Enabled.Value $before.LeftEnabled 'mode change keeps the saved left enabled flag'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Monitor.Value $before.LeftMonitor 'mode change keeps the left monitor'
            Assert-Equal $ctx.Model.Routing.Routes['left'].X.Value $before.LeftX 'mode change keeps left X'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Y.Value $before.LeftY 'mode change keeps left Y'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Width.Value $before.LeftWidth 'mode change keeps left width'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Height.Value $before.LeftHeight 'mode change keeps left height'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Fit.Value $before.LeftFit 'mode change keeps left fit'
            Assert-Equal $ctx.Model.Routing.Routes['left'].RenderLive2D.Value $before.LeftLive2D 'mode change keeps left RenderLive2D'
            Assert-Equal $ctx.Model.Routing.Routes['right'].Enabled.Value $before.RightEnabled 'mode change keeps right enabled flag'
            Assert-Equal $ctx.Model.Routing.Routes['right'].RenderLive2D.Value $before.RightLive2D 'mode change keeps right RenderLive2D'
            Assert-Equal $ctx.Model.Routing.MissingMonitor.Value $before.Missing 'mode change keeps the missing-monitor policy'
            Select-TestMode -Context $ctx -Value '1'
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True $ctx.Model.Routing.Enabled.Value 'custom layout maps to Enabled=1'
            Assert-True (-not $ctx.Controls.LegacyGroup.Visible) 'game-windows group hides again'
            Assert-True $ctx.RouteUi['left'].RenderLive2D.Enabled 'left Live2D active again in custom layout'
            Assert-Equal $ctx.Model.Routing.Routes['left'].X.Value $before.LeftX 'round trip keeps left X'
            Assert-Equal $ctx.Model.Routing.Routes['left'].RenderLive2D.Value $before.LeftLive2D 'round trip keeps left RenderLive2D'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'outputs', 'Enabled', 0)) 1 'Win32 reads the chosen custom layout'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'X', 0)) 10 'Win32 keeps left X after the round trip'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.left', 'Fit')) 'stretch' 'Win32 keeps left fit'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'RenderLive2D', 1)) 0 'Win32 keeps left RenderLive2D'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'outputs', 'MissingMonitor')) 'primary' 'Win32 keeps the missing-monitor policy'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal (Get-TestModeValue $ctx) '1' 'reload keeps the chosen mode'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()

            # An unreadable saved master must stay visible and untouched until
            # the user picks a mode; nothing may be normalized on load.
            $badIni = New-TestFile 'form-mode-invalid.ini' "[outputs]`r`nEnabled=bogus`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=0`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`nRenderLive2D=1`r`n"
            $badBefore = [System.IO.File]::ReadAllBytes($badIni)
            $ctx2 = New-TestForm -ConfigPath $badIni -Monitors $monitors
            $ctx2.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx2.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx2.Model.Routing.Enabled.Raw 'bogus' 'invalid saved master is preserved verbatim'
            Assert-True (-not $ctx2.Model.Routing.Enabled.Valid) 'invalid saved master stays invalid'
            Assert-Equal $ctx2.Controls.ModeCombo.SelectedItem.Kind 'invalid' 'invalid saved master is shown as an entry'
            Assert-Match $ctx2.Controls.ModeCombo.SelectedItem.Label 'Invalid saved value' 'invalid entry is labelled'
            Assert-True (@($ctx2.Model.Validation.Errors | Where-Object { $_.ControlKey -eq 'routing.enabled' }).Count -ge 1) 'invalid master is a validation error'
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($badIni))) (Get-BytesKey $badBefore) 'loading does not migrate the file'
            $ctx2.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx2.Messages.Count -ge 1) 'Save is refused for the invalid master'
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($badIni))) (Get-BytesKey $badBefore) 'refused Save writes nothing'
            Assert-Equal $ctx2.Model.Routing.Enabled.Raw 'bogus' 'refused Save does not normalize the value'
            Assert-Equal $ctx2.Controls.Tabs.SelectedTab.Text 'Output layout' 'invalid master navigates to the output page'
            Select-TestMode -Context $ctx2 -Value '1'
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx2.Model.Routing.Enabled.Raw '1' 'choosing custom layout replaces the invalid value'
            Assert-Equal @($ctx2.Model.Validation.Errors | Where-Object { $_.ControlKey -eq 'routing.enabled' }).Count 0 'mode error clears after the choice'
            $ctx2.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx2.Messages.Count 1 'the earlier refusal is the only message'
            $apiBad = Get-ApiCopy $badIni
            Assert-Equal ([GdTestIniApi]::GetInt($apiBad, 'outputs', 'Enabled', 0)) 1 'Win32 reads the chosen mode'
            Assert-Equal ([GdTestIniApi]::GetInt($apiBad, 'output.left', 'Enabled', 1)) 0 'left route value kept'
            $ctx2.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal (Get-TestModeValue $ctx2) '1' 'reload sees the saved mode'
            $ctx2.AllowClose = $true
            $ctx2.Form.Close()
            $ctx2.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: restore game rendering defaults is in-memory and keeps the layout' {
            # A user-specific layout: 1080p at 144 Hz, a touch rectangle on a
            # side monitor, an unknown key and both side Render Live2D off.
            # Restoring the game rendering defaults may change rendering only.
            $ini = New-TestFile 'form-restore.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=144`r`nAnimationTiming=2`r`nNoteSmoothing=1`r`nDiagnostics=1`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`nCustomKey=KeepMe`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=primary`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=10`r`nY=20`r`nWidth=960`r`nHeight=1920`r`nFit=stretch`r`nRenderLive2D=0`r`n[output.right]`r`nEnabled=0`r`nMonitor=\\.\DISPLAY2`r`nX=970`r`nY=20`r`nWidth=960`r`nHeight=1920`r`nRenderLive2D=0`r`n[output.touch]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nX=-100`r`nY=-50`r`nWidth=800`r`nHeight=1280`r`nFit=stretch`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Dirty) 'loaded file starts clean'
            $beforeBytes = [System.IO.File]::ReadAllBytes($ini)
            $ctx.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.RestoreRenderingDefaults.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True $ctx.Dirty 'restore marks the editor dirty'
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($ini))) (Get-BytesKey $beforeBytes) 'restore never writes the file'
            # Rendering fields become the game values, in the model and in the UI.
            Assert-Equal $ctx.Model.Display.Width.Value 3840 'restore width'
            Assert-Equal $ctx.Model.Display.Height.Value 2160 'restore height'
            Assert-Equal $ctx.Model.Display.Refresh.Value 60 'restore refresh'
            Assert-Equal $ctx.Model.Display.AnimationTiming.Value 0 'restore animation timing'
            Assert-Equal $ctx.Model.Display.NoteSmoothing.Value $false 'restore note smoothing off'
            Assert-Equal $ctx.Model.Display.Diagnostics.Value $false 'restore diagnostics off'
            Assert-Equal $ctx.Model.Display.DisableLive2D.Value $false 'restore legacy Live2D off'
            Assert-Equal $ctx.Model.Display.DisableSideCompositing.Value $false 'restore legacy side compositing off'
            Assert-Equal $ctx.Controls.Resolution.SelectedItem.Value '3840x2160' 'resolution combo follows the restore'
            Assert-Equal ([string]$ctx.Controls.Refresh.Text) '60' 'refresh box follows the restore'
            Assert-Equal $ctx.Controls.AnimationTiming.SelectedItem.Value '0' 'animation combo follows the restore'
            Assert-True (-not $ctx.Controls.NoteSmoothing.Checked) 'note smoothing box follows the restore'
            Assert-True (-not $ctx.Controls.Diagnostics.Checked) 'diagnostics box follows the restore'
            # The user's output layout is untouched.
            Assert-Equal (Get-TestModeValue $ctx) '1' 'monitor management mode preserved'
            Assert-Equal $ctx.Model.Routing.MissingMonitor.Value 'primary' 'missing-monitor policy preserved'
            Assert-True $ctx.Model.Routing.Routes['main'].Enabled.Value 'main stays on'
            Assert-True $ctx.Model.Routing.Routes['left'].Enabled.Value 'left stays on'
            Assert-True (-not $ctx.Model.Routing.Routes['right'].Enabled.Value) 'right stays off'
            Assert-True $ctx.Model.Routing.Routes['touch'].Enabled.Value 'touch stays on'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Monitor.Value "\\.\DISPLAY2" 'left monitor preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].X.Value 10 'left X preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Y.Value 20 'left Y preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Width.Value 960 'left width preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Height.Value 1920 'left height preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Fit.Value 'stretch' 'left fit preserved'
            Assert-Equal $ctx.Model.Routing.Routes['right'].X.Value 970 'inactive right geometry preserved'
            Assert-Equal $ctx.Model.Routing.Routes['touch'].X.Value -100 'touch negative X preserved'
            Assert-Equal $ctx.Model.Routing.Routes['touch'].Y.Value -50 'touch negative Y preserved'
            # Per-side Live2D is a rendering preference: both sides come back on.
            Assert-True $ctx.Model.Routing.Routes['left'].RenderLive2D.Value 'left Render Live2D restored on'
            Assert-True $ctx.Model.Routing.Routes['right'].RenderLive2D.Value 'right Render Live2D restored on'
            Assert-True $ctx.RouteUi['left'].RenderLive2D.Checked 'left checkbox follows the restore'
            Assert-True $ctx.RouteUi['right'].RenderLive2D.Checked 'right checkbox follows the restore'
            # A second click changes nothing and keeps the same pending edits.
            $snapshotBefore = Get-GdModelSnapshot -Model $ctx.Model
            $ctx.Controls.RestoreRenderingDefaults.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            $snapshotAfter = Get-GdModelSnapshot -Model $ctx.Model
            foreach ($key in $snapshotBefore.Keys) {
                Assert-Equal ([string]$snapshotAfter[$key].Value) ([string]$snapshotBefore[$key].Value) "second restore keeps $key"
            }
            Assert-Equal $ctx.Messages.Count 0 'second restore shows no message'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            Assert-True (-not $ctx.Dirty) 'saved form is clean'
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 3840 'Win32 reads restored width'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Height', 0)) 2160 'Win32 reads restored height'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 0)) 60 'Win32 reads restored refresh'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'AnimationTiming', 7)) 0 'Win32 reads restored timing'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'NoteSmoothing', 1)) 0 'Win32 reads restored note smoothing'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Diagnostics', 1)) 0 'Win32 reads restored diagnostics'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableLive2D', 1)) 0 'Win32 reads restored legacy Live2D'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableSideCompositing', 1)) 0 'Win32 reads restored side compositing'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'display', 'CustomKey')) 'KeepMe' 'unknown key preserved'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'outputs', 'Enabled', 0)) 1 'routing stays enabled'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'outputs', 'MissingMonitor')) 'primary' 'missing-monitor policy kept in the file'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Enabled', 0)) 1 'main stays enabled'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'Enabled', 1)) 1 'left stays enabled'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'Enabled', 1)) 0 'right stays disabled'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.touch', 'Enabled', 0)) 1 'touch stays enabled'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'X', 0)) 10 'left X kept in the file'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'Height', 0)) 1920 'left height kept in the file'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.left', 'Fit')) 'stretch' 'left fit kept in the file'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'RenderLive2D', 0)) 1 'left RenderLive2D restored'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'RenderLive2D', 0)) 1 'disabled right RenderLive2D restored'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.touch', 'X', 0)) -100 'touch negative X kept in the file'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.Width.Value 3840 'reload keeps the restored width'
            Assert-Equal $ctx.Model.Display.Refresh.Value 60 'reload keeps the restored refresh'
            Assert-Equal $ctx.Model.Routing.Routes['left'].X.Value 10 'reload keeps the layout'
            Assert-True $ctx.RouteUi['right'].RenderLive2D.Checked 'reload keeps right Render Live2D'
            # A file that already uses the game rendering values stays clean.
            $ctx.Controls.RestoreRenderingDefaults.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Dirty) 'restore on game defaults leaves the form clean'
            $apiAfter = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiAfter, 'display', 'Width', 0)) 3840 'already-native restore writes nothing new'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: restore recovers invalid rendering values but keeps route errors' {
            # Malformed rendering values plus malformed route values in the same
            # file: the restore must fix rendering (including the invalid combo
            # entries) and must leave every routing problem exactly as saved.
            $ini = New-TestFile 'form-restore-invalid.ini' "[display]`r`nWidth=1000`r`nHeight=1000`r`nRefresh=abc`r`nAnimationTiming=7`r`nNoteSmoothing=1`r`nDiagnostics=1`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`nUnknownKey=KeepMe`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=nonsense`r`nX=99999999999`r`nY=0`r`nWidth=960`r`nHeight=1920`r`nFit=fill`r`nRenderLive2D=1`r`n[output.right]`r`nEnabled=0`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n[output.touch]`r`nEnabled=0`r`nMonitor=primary`r`nWidth=0`r`nHeight=0`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            $displayErrors = @($ctx.Model.Validation.Errors | Where-Object { $_.ControlKey -like 'display.*' })
            Assert-True ($displayErrors.Count -ge 3) 'malformed rendering values are errors before the restore'
            Assert-Equal $ctx.Controls.Resolution.SelectedItem.Kind 'invalid' 'resolution starts on the invalid entry'
            Assert-Equal $ctx.Controls.AnimationTiming.SelectedItem.Kind 'invalid' 'animation starts on the invalid entry'
            $beforeBytes = [System.IO.File]::ReadAllBytes($ini)
            $ctx.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.RestoreRenderingDefaults.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            # The restored rendering fields are valid immediately, and the
            # closed combos no longer show the "invalid saved value" entries.
            foreach ($field in @('Width', 'Height', 'Refresh', 'AnimationTiming', 'NoteSmoothing', 'Diagnostics', 'DisableLive2D', 'DisableSideCompositing')) {
                Assert-True $ctx.Model.Display.$field.Valid "restored $field is valid"
                Assert-True ($null -eq $ctx.Model.Display.$field.Error) "restored $field has no stale error"
            }
            Assert-Equal $ctx.Model.Display.Width.Value 3840 'restored width value'
            Assert-Equal $ctx.Model.Display.Height.Value 2160 'restored height value'
            Assert-Equal $ctx.Model.Display.Refresh.Value 60 'restored refresh value'
            Assert-Equal $ctx.Model.Display.AnimationTiming.Value 0 'restored timing value'
            Assert-Equal $ctx.Controls.Resolution.SelectedItem.Kind 'resolution' 'resolution combo leaves the invalid entry'
            Assert-Equal $ctx.Controls.Resolution.SelectedItem.Value '3840x2160' 'resolution combo selects the Game default'
            Assert-ComboTextFits -Combo $ctx.Controls.Resolution -Name 'restored Game default resolution'
            Assert-Equal $ctx.Controls.AnimationTiming.SelectedItem.Kind '0' 'animation combo leaves the invalid entry'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.AnimationTiming)) 'restore page does not host the moved animation control'
            Assert-True ($ctx.RouteUi['main'].Card.Contains($ctx.Controls.AnimationTiming)) 'restored animation control stays in the main card'
            Assert-Equal ([string]$ctx.Controls.Refresh.Text) '60' 'refresh box shows the restored value'
            Assert-Equal @($ctx.Model.Validation.Errors | Where-Object { $_.ControlKey -like 'display.*' }).Count 0 'no rendering errors remain'
            # Invalid route values are preserved verbatim and still block Save.
            Assert-Equal $ctx.Model.Routing.Routes['left'].Monitor.Raw 'nonsense' 'invalid monitor raw preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].X.Raw '99999999999' 'overflowing X raw preserved'
            Assert-Equal $ctx.Model.Routing.Routes['left'].Fit.Raw 'fill' 'invalid fit raw preserved'
            $routeErrors = @($ctx.Model.Validation.Errors | Where-Object { $_.ControlKey -like 'route.left.*' })
            Assert-True ($routeErrors.Count -ge 3) 'invalid route values are still errors'
            Assert-True $ctx.Dirty 'restore marks the editor dirty'
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($ini))) (Get-BytesKey $beforeBytes) 'restore does not write the file'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx.Messages.Count -ge 1) 'Save is refused while route errors remain'
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($ini))) (Get-BytesKey $beforeBytes) 'refused Save writes nothing'
            # Correct the route, then Save writes the restored rendering values.
            $leftRoute = $ctx.Model.Routing.Routes['left']
            $leftRoute.Monitor.Raw = "\\.\DISPLAY2"
            $leftRoute.Monitor.Touched = $true
            $leftRoute.X.Raw = '10'
            $leftRoute.X.Touched = $true
            $leftRoute.Fit.Raw = 'contain'
            $leftRoute.Fit.Touched = $true
            Update-GdUi -Context $ctx
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal @($ctx.Model.Validation.Errors).Count 0 'corrected route has no errors'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Dirty) 'saved form is clean'
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 3840 'saved restored width'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Height', 0)) 2160 'saved restored height'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 0)) 60 'saved restored refresh'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'AnimationTiming', 7)) 0 'saved restored timing'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'X', 0)) 10 'corrected route X saved'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.left', 'Fit')) 'contain' 'corrected fit saved'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'display', 'UnknownKey')) 'KeepMe' 'unknown key preserved'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: game windows group is usable only in game controlled mode' {
            $ini = New-TestFile 'form-legacy-mode.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=120`r`nAnimationTiming=2`r`nNoteSmoothing=1`r`nDiagnostics=0`r`nDisableLive2D=1`r`nDisableSideCompositing=1`r`n"
            $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal (Get-TestModeValue $ctx) '0' 'a legacy file opens in game controlled mode'
            Assert-True $ctx.Controls.LegacyGroup.Visible 'game-windows section is visible in game controlled mode'
            Assert-True $ctx.Controls.DisableLive2D.Enabled 'game-window Live2D toggle enabled'
            Assert-True $ctx.Controls.DisableSideCompositing.Enabled 'game-window side toggle enabled'
            Assert-True ($ctx.Controls.LegacyGroup.Controls[0].Top -ge ($ctx.Controls.LegacyGroup.Font.Height + 2)) 'game-windows caption is clear'
            Assert-True ($ctx.Controls.LegacyGroup.ClientSize.Height -gt ($ctx.Controls.LegacyGroup.Controls[0].Top + 40)) 'game-windows body is not collapsed'
            Assert-True $ctx.Controls.OutputTab.Contains($ctx.Controls.DisableLive2D) 'game-window toggle is on the output layout page'
            Assert-True (-not $ctx.Controls.Tabs.TabPages[1].Contains($ctx.Controls.DisableLive2D)) 'game-window toggle is not on Other settings'
            Assert-True $ctx.Controls.Resolution.Enabled 'main resolution usable in game controlled mode'
            Assert-True $ctx.Controls.Refresh.Enabled 'refresh usable in game controlled mode'
            Assert-True $ctx.Controls.AnimationTiming.Enabled 'animation timing usable in game controlled mode'
            Assert-True $ctx.Controls.NoteSmoothing.Enabled 'note smoothing usable in game controlled mode'
            Assert-True $ctx.RouteUi['main'].Card.Enabled 'main card enabled for the resolution'
            Assert-True (-not $ctx.RouteUi['left'].Card.Enabled) 'side cards disabled in game controlled mode'
            Assert-True (-not $ctx.RouteUi['main'].EnabledCheck.Enabled) 'main output switch disabled in game controlled mode'
            Assert-True (-not $ctx.RouteUi['left'].RenderLive2D.Enabled) 'side Live2D preference inactive in game controlled mode'
            $ctx.Controls.DisableLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.DisableLive2D.Value $false 'game-window toggle updates the display field'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableLive2D', 1)) 0 'Win32 reads game-window toggle 0'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableSideCompositing', 0)) 1 'other game-window toggle unchanged'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Controls.DisableLive2D.Checked) 'reload keeps game-window toggle off'
            Assert-True $ctx.Controls.LegacyGroup.Visible 'reload stays in game controlled mode'
            # The handler must write to the model replaced by Reload.
            $ctx.Controls.DisableLive2D.Checked = $true
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.DisableLive2D.Value $true 'game-window toggle edits the current model after reload'
            $ctx.Controls.DisableLive2D.Checked = $false
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Model.Display.DisableLive2D.Value $false 'game-window toggle can be set off again'
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-legacy.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-legacy.png') -Name 'config-gui-legacy.png'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: validation navigation selects the tab that owns the control' {
            # Resolution errors must move to Output layout (main card), not the
            # Other settings page.
            $resolutionIni = New-TestFile 'form-nav-resolution.ini' "[display]`r`nWidth=1000`r`nHeight=1000`r`nRefresh=120`r`n`r`n[outputs]`r`nEnabled=0`r`n"
            $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
            $ctx = New-TestForm -ConfigPath $resolutionIni -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx.Messages.Count -ge 1) 'resolution error is reported'
            Assert-Equal $ctx.Controls.Tabs.SelectedTab.Text 'Output layout' 'resolution error selects Output layout'
            Assert-True ($ctx.ControlMap['display.Width'] -eq $ctx.Controls.Resolution) 'resolution control map entry follows the move'
            $ctx.AllowClose = $true; $ctx.Form.Close(); $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()

            # Legacy [display] errors also belong to Output layout now.
            $legacyIni = New-TestFile 'form-nav-legacy.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=120`r`nDisableLive2D=maybe`r`n`r`n[outputs]`r`nEnabled=0`r`n"
            $ctx2 = New-TestForm -ConfigPath $legacyIni -Monitors $monitors
            $ctx2.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx2.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            $ctx2.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx2.Messages.Count -ge 1) 'legacy error is reported'
            Assert-Equal $ctx2.Controls.Tabs.SelectedTab.Text 'Output layout' 'legacy error selects Output layout'
            Assert-True ($ctx2.Controls.LegacyGroup.Visible) 'legacy section is present for the error focus'
            $ctx2.AllowClose = $true; $ctx2.Form.Close(); $ctx2.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()

            # The moved rendering errors belong to Output layout and the main card.
            $timingIni = New-TestFile 'form-nav-timing.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=30`r`nAnimationTiming=7`r`nNoteSmoothing=maybe`r`n`r`n[outputs]`r`nEnabled=0`r`n"
            $ctx3 = New-TestForm -ConfigPath $timingIni -Monitors $monitors
            $ctx3.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx3.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            $ctx3.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx3.Messages.Count -ge 1) 'timing error is reported'
            Assert-Equal $ctx3.Controls.Tabs.SelectedTab.Text 'Output layout' 'moved rendering error selects Output layout'
            $mainCard = $ctx3.RouteUi['main'].Card
            foreach ($movedControl in @($ctx3.Controls.Refresh, $ctx3.Controls.AnimationTiming, $ctx3.Controls.NoteSmoothing)) {
                Assert-True ($mainCard.Contains($movedControl)) 'rendering error control lives in the main card'
            }
            # Each moved control navigates to Output layout and is scrolled into view.
            foreach ($movedControl in @($ctx3.Controls.Refresh, $ctx3.Controls.AnimationTiming, $ctx3.Controls.NoteSmoothing)) {
                $ctx3.Controls.Tabs.SelectedIndex = 1
                [System.Windows.Forms.Application]::DoEvents()
                $null = Focus-GdControl -Context $ctx3 -Control $movedControl
                [System.Windows.Forms.Application]::DoEvents()
                Assert-Equal $ctx3.Controls.Tabs.SelectedTab.Text 'Output layout' 'moved control selects Output layout'
                $movedPoint = $ctx3.Controls.OutputTab.PointToClient($movedControl.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True ($movedPoint.Y -ge 0 -and ($movedPoint.Y + $movedControl.Height) -le $ctx3.Controls.OutputTab.ClientSize.Height) 'moved control is scrolled into view'
            }
            $ctx3.AllowClose = $true; $ctx3.Form.Close(); $ctx3.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()

            # Diagnostics errors still belong to Other settings.
            $diagIni = New-TestFile 'form-nav-diagnostics.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=120`r`nDiagnostics=maybe`r`n`r`n[outputs]`r`nEnabled=0`r`n"
            $ctx4 = New-TestForm -ConfigPath $diagIni -Monitors $monitors
            $ctx4.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx4.Controls.Tabs.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            $ctx4.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx4.Messages.Count -ge 1) 'diagnostics error is reported'
            Assert-Equal $ctx4.Controls.Tabs.SelectedTab.Text 'Other settings' 'diagnostics error selects Other settings'
            Assert-True ($ctx4.Controls.Tabs.SelectedTab.Contains($ctx4.Controls.Diagnostics)) 'diagnostics control lives on Other settings'
            $ctx4.AllowClose = $true; $ctx4.Form.Close(); $ctx4.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: missing target shows defaults, saves main geometry and scrolls at 1280x720' {
            $ini = Join-Path $script:TestDir 'form-new.ini'
            if (Test-Path -LiteralPath $ini) { Remove-Item -LiteralPath $ini -Force }
            $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not (Test-Path -LiteralPath $ini)) 'form load does not create the file'
            Assert-True $ctx.Model.CreatedFromDefaults 'form shows the recommended model'
            Assert-True (-not $ctx.Dirty) 'recommended model starts clean'
            Assert-Equal $ctx.Model.Display.Refresh.Value 60 'game-default refresh in the form'
            Assert-Equal $ctx.Model.Display.AnimationTiming.Value 0 'game-default timing in the form'
            Assert-Equal $ctx.Model.Routing.Routes['main'].Enabled.Value $true 'recommended main on'
            Assert-Equal $ctx.Controls.Resolution.SelectedItem.Value '3840x2160' 'resolution combo shows the game default 3840x2160'
            Assert-Equal $ctx.Controls.Resolution.SelectedItem.Label '3840 × 2160 (4K) — Game default' 'Game default resolution is labelled'
            Assert-ComboTextFits -Combo $ctx.Controls.Resolution -Name 'Game default resolution'
            Assert-Equal (Get-TestModeValue $ctx) '1' 'a new configuration opens in custom layout'
            Assert-Equal $ctx.Controls.ModeCombo.SelectedItem.Label 'Custom layout' 'mode caption for the default'
            Assert-ComboTextFits -Combo $ctx.Controls.ModeCombo -Name 'default monitor management mode'
            Assert-True (-not $ctx.Controls.LegacyGroup.Visible) 'game-windows group hidden for the routed default'
            Assert-True ((Get-TestHeaderGap -Context $ctx) -ge 0 -and (Get-TestHeaderGap -Context $ctx) -le 12) 'default header has no blank band'
            Assert-True $ctx.RouteUi['left'].RenderLive2D.Checked 'left side characters default checked'
            Assert-True $ctx.RouteUi['left'].RenderLive2D.Enabled 'left checkbox is editable while its output is off'
            Assert-True $ctx.RouteUi['right'].RenderLive2D.Enabled 'right checkbox is editable while its output is off'
            Assert-True $ctx.Controls.SaveButton.Visible 'save bar visible at 1280x720'
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh.png') -Name 'config-gui-fresh.png'
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Messages.Count 0 ('unexpected messages: ' + (($ctx.Messages | ForEach-Object { $_.Text }) -join '; '))
            Assert-True (Test-Path -LiteralPath $ini) 'Save creates the missing file'
            Assert-True (-not $ctx.Dirty) 'saved form is clean'
            $apiPath = Get-ApiCopy $ini
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Width', 0)) 3840 'Win32 reads game-default width'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Height', 0)) 2160 'Win32 reads game-default height'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'Refresh', 60)) 60 'Win32 reads native refresh'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'AnimationTiming', 7)) 0 'Win32 reads native timing'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'display', 'DisableLive2D', 1)) 0 'Win32 reads legacy default off'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'outputs', 'Enabled', 0)) 1 'Win32 reads routing on'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Enabled', 0)) 1 'Win32 reads main on'
            Assert-Equal ([GdTestIniApi]::Get($apiPath, 'output.main', 'Monitor')) 'primary' 'Win32 reads main monitor'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Width', 99)) 0 'Win32 reads main width'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.main', 'Height', 99)) 0 'Win32 reads main height'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'Enabled', 1)) 0 'Win32 reads left off'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.left', 'RenderLive2D', 0)) 1 'Win32 reads left RenderLive2D'
            Assert-Equal ([GdTestIniApi]::GetInt($apiPath, 'output.right', 'RenderLive2D', 0)) 1 'Win32 reads right RenderLive2D'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (-not $ctx.Model.CreatedFromDefaults) 'reload is a normal file'
            Assert-Equal $ctx.Model.Routing.Routes['main'].Monitor.Value 'primary' 'reload keeps main monitor'
            # Fresh Main settings: the four main-render controls must be
            # visible together in one real screenshot.
            $ctx.Controls.Tabs.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            $scroll = [int](-$ctx.Controls.OutputTab.AutoScrollPosition.Y)
            $resolutionInTab = $ctx.Controls.OutputTab.PointToClient($ctx.Controls.Resolution.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            $ctx.Controls.OutputTab.AutoScrollPosition = New-Object System.Drawing.Point(0, [System.Math]::Max(0, $scroll + $resolutionInTab.Y - 8))
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 150
            foreach ($movedControl in @($ctx.Controls.Resolution, $ctx.Controls.Refresh, $ctx.Controls.AnimationTiming, $ctx.Controls.NoteSmoothing)) {
                $movedPoint = $ctx.Controls.OutputTab.PointToClient($movedControl.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True ($movedPoint.Y -ge 0 -and ($movedPoint.Y + $movedControl.Height) -le $ctx.Controls.OutputTab.ClientSize.Height) 'fresh moved main-screen control visible together'
            }
            Assert-Equal $ctx.Controls.AnimationTiming.SelectedItem.Label '0 — Original timing (Game default)' 'Game default animation option is labelled'
            Assert-ComboTextFits -Combo $ctx.Controls.AnimationTiming -Name 'Game default animation timing'
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh-main.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh-main.png') -Name 'config-gui-fresh-main.png'
            # Other settings page of the same fresh file: the restore action
            # must be readable and unclipped at 1280x720.
            $ctx.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            Assert-Equal $ctx.Controls.Tabs.SelectedTab.Text 'Other settings' 'Other settings tab selected for the fresh default'
            Assert-True ($ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.RestoreRenderingDefaults)) 'Other settings hosts the restore action'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.Refresh)) 'fresh Other settings does not host refresh'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.AnimationTiming)) 'fresh Other settings does not host animation timing'
            Assert-True (-not $ctx.Controls.Tabs.SelectedTab.Contains($ctx.Controls.NoteSmoothing)) 'fresh Other settings does not host note smoothing'
            Assert-True (-not $ctx.Controls.NoteSmoothing.Checked) 'native note smoothing is off by default'
            $restorePoint = $ctx.Form.PointToClient($ctx.Controls.RestoreRenderingDefaults.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True ($restorePoint.X -ge 0 -and ($restorePoint.X + $ctx.Controls.RestoreRenderingDefaults.Width) -le $ctx.Form.ClientSize.Width) 'restore button not clipped at right'
            Assert-True ($restorePoint.Y -ge 0 -and ($restorePoint.Y + $ctx.Controls.RestoreRenderingDefaults.Height) -le $ctx.Form.ClientSize.Height) 'restore button inside the Other settings page'
            Assert-True ($ctx.Controls.RestoreRenderingDefaults.Text.Length -gt 0) 'restore button has a readable caption'
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh-other.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh-other.png') -Name 'config-gui-fresh-other.png'
            $ctx.Controls.Tabs.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            # Scroll the small window to the side cards; the save bar must stay
            # fixed and the Live2D switches must be visible and editable.
            $ctx.Controls.Tabs.SelectedIndex = 0
            [System.Windows.Forms.Application]::DoEvents()
            $scroll = [int](-$ctx.Controls.OutputTab.AutoScrollPosition.Y)
            $leftCardPoint = $ctx.Controls.OutputTab.PointToClient($ctx.RouteUi['left'].Card.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            $ctx.Controls.OutputTab.AutoScrollPosition = New-Object System.Drawing.Point(0, [System.Math]::Max(0, $scroll + $leftCardPoint.Y - 8))
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 200
            Assert-True $ctx.Controls.SaveButton.Visible 'save bar stays visible while scrolling'
            $savePoint = $ctx.Form.PointToClient($ctx.Controls.SaveButton.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True (($savePoint.Y + $ctx.Controls.SaveButton.Height) -le $ctx.Form.ClientSize.Height) 'save bar stays inside the form while scrolling'
            Assert-True ($ctx.Controls.OutputTab.VerticalScroll.Value -gt 0) 'output page actually scrolled'
            $leftOnScreen = $ctx.Controls.OutputTab.PointToClient($ctx.RouteUi['left'].RenderLive2D.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True ($leftOnScreen.Y -ge 0 -and ($leftOnScreen.Y + $ctx.RouteUi['left'].RenderLive2D.Height) -le $ctx.Controls.OutputTab.ClientSize.Height) 'side Live2D switch reachable at 1280x720'
            $null = Save-GdFormScreenshot -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh-side.png')
            Assert-ScreenshotMatchesForm -Context $ctx -Path (Join-Path $script:ArtifactDir 'config-gui-fresh-side.png') -Name 'config-gui-fresh-side.png'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: simulated 2x layout scale keeps cards, new controls and save bar usable' {
            $ini = New-TestFile 'form-scaled.ini' "[display]`r`nRefresh=120`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n[output.left]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nWidth=0`r`nHeight=0`r`nRenderLive2D=1`r`n[output.right]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY2`r`nWidth=0`r`nHeight=0`r`nRenderLive2D=0`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            # Synthetic layout scaling only. The host DPI is not changed (and
            # the editor must never change OS settings), so this is NOT a
            # mixed-DPI or real 200% validation. Capture each control's font
            # once, before mutating anything, then scale bounds and recreate
            # each font from that original size exactly once. This avoids the
            # inherited-font cascade that doubling recursively would cause.
            $fontSnapshot = New-Object System.Collections.ArrayList
            $snapshotFonts = $null
            $snapshotFonts = {
                param($parent)
                foreach ($child in @($parent.Controls)) {
                    if ($null -ne $child.Font) {
                        [void]$fontSnapshot.Add([pscustomobject]@{
                            Control = $child
                            Size    = [double]$child.Font.Size
                            Family  = $child.Font.FontFamily
                            Style   = $child.Font.Style
                            Unit    = $child.Font.Unit
                        })
                    }
                    if ($child.Controls.Count -gt 0) { & $snapshotFonts $child }
                }
            }
            & $snapshotFonts $ctx.Form
            $originalSizes = @{}
            foreach ($entry in $fontSnapshot) { $originalSizes[$entry.Control] = $entry.Size }
            $ctx.Form.Scale((New-Object System.Drawing.SizeF(2, 2)))
            $testFonts = New-Object System.Collections.ArrayList
            foreach ($entry in $fontSnapshot) {
                $newFont = New-Object System.Drawing.Font($entry.Family, [float]($entry.Size * 2), $entry.Style, $entry.Unit)
                [void]$testFonts.Add($newFont)
                $entry.Control.Font = $newFont
            }
            $fixGroupPadding = $null
            $fixGroupPadding = {
                param($parent)
                foreach ($child in @($parent.Controls)) {
                    if ($child -is [System.Windows.Forms.GroupBox]) {
                        $child.Padding = New-Object System.Windows.Forms.Padding($child.Padding.Left, [int]($child.Font.Height + 8), $child.Padding.Right, $child.Padding.Bottom)
                    }
                    if ($child.Controls.Count -gt 0) { & $fixGroupPadding $child }
                }
            }
            & $fixGroupPadding $ctx.Form
            $ctx.Form.Size = New-Object System.Drawing.Size(2560, 1440)
            [System.Windows.Forms.Application]::DoEvents()
            Update-GdOutputWidths -Context $ctx
            Update-GdCardWidths -Context $ctx
            [System.Windows.Forms.Application]::DoEvents()
            Start-Sleep -Milliseconds 250
            # No cascaded giant fonts: every control is exactly twice its own
            # captured original, and nothing exceeds the largest design size.
            foreach ($entry in $fontSnapshot) {
                Assert-True ([System.Math]::Abs($entry.Control.Font.Size - ($entry.Size * 2)) -lt 0.01) 'each font scaled exactly once'
                Assert-True ($entry.Control.Font.Size -le 32) ("font cascade detected: $($entry.Control.Font.Size)pt on $($entry.Control.GetType().Name)")
            }
            Assert-True $ctx.Controls.SaveButton.Visible 'save bar visible in simulated scale'
            $savePoint = $ctx.Form.PointToClient($ctx.Controls.SaveButton.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True (($savePoint.X + $ctx.Controls.SaveButton.Width) -le $ctx.Form.ClientSize.Width) 'save bar inside width in simulated scale'
            Assert-True (($savePoint.Y + $ctx.Controls.SaveButton.Height) -le $ctx.Form.ClientSize.Height) 'save bar inside height in simulated scale'
            Assert-True ($ctx.Controls.Resolution.Parent.Parent.Parent -eq $ctx.RouteUi['main'].Card) 'resolution stays in the main card when scaled'
            Assert-True ($ctx.Controls.Refresh.Parent.Parent.Parent -eq $ctx.RouteUi['main'].Card) 'refresh stays in the main card when scaled'
            Assert-True ($ctx.Controls.AnimationTiming.Parent.Parent.Parent -eq $ctx.RouteUi['main'].Card) 'animation timing stays in the main card when scaled'
            Assert-True ($ctx.Controls.NoteSmoothing.Parent.Parent.Parent -eq $ctx.RouteUi['main'].Card) 'note smoothing stays in the main card when scaled'
            Assert-True (-not $ctx.Controls.ContainsKey('Preview')) 'no preview control in the scaled layout'
            Assert-True ($ctx.RouteUi['left'].RenderLive2D.Parent.Parent.Parent -eq $ctx.RouteUi['left'].Card) 'left checkbox stays in its card when scaled'
            Assert-True (-not $ctx.Controls.LegacyGroup.Visible) 'game-windows group stays collapsed when scaled'
            foreach ($definition in $script:GdRoleDefinitions) {
                $cardUi = $ctx.RouteUi[$definition.Key]
                $deepest = Get-TestMaxBottom -Parent $cardUi.Card
                Assert-True ($deepest -le $cardUi.Card.ClientSize.Height) ("scaled descendant clipped in $($definition.Key) card: deepest=$deepest height=$($cardUi.Card.ClientSize.Height)")
                $fitPoint = $cardUi.Card.PointToClient($cardUi.FitCombo.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True (($fitPoint.Y + $cardUi.FitCombo.Height) -le $cardUi.Card.ClientSize.Height) ("scaled Fit combo clipped in $($definition.Key) card")
                Assert-True ($cardUi.FitCombo.Visible -and $cardUi.FitCombo.Enabled) ("scaled Fit combo unusable in $($definition.Key) card")
                Assert-ComboTextFits -Combo $cardUi.FitCombo -Name "scaled $($definition.Key) scaling choice"
            }
            Assert-Equal (Get-TestModeValue $ctx) '1' 'scaled layout keeps custom mode'
            Assert-True ((Get-TestHeaderGap -Context $ctx) -ge 0 -and (Get-TestHeaderGap -Context $ctx) -le 12) 'scaled header has no blank band'
            Assert-ComboTextFits -Combo $ctx.Controls.ModeCombo -Name 'scaled monitor management mode'
            Assert-ComboTextFits -Combo $ctx.Controls.AnimationTiming -Name 'scaled animation timing'
            Assert-ComboTextFits -Combo $ctx.Controls.Resolution -Name 'scaled resolution'
            foreach ($movedControl in @($ctx.Controls.Refresh, $ctx.Controls.AnimationTiming, $ctx.Controls.NoteSmoothing)) {
                $movedPoint = $ctx.RouteUi['main'].Card.PointToClient($movedControl.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                Assert-True ($movedPoint.X -ge 0 -and ($movedPoint.X + $movedControl.Width) -le $ctx.RouteUi['main'].Card.ClientSize.Width) 'scaled moved control fits the main card width'
            }
            $livePoint = $ctx.RouteUi['left'].Card.PointToClient($ctx.RouteUi['left'].RenderLive2D.PointToScreen((New-Object System.Drawing.Point(0, 0))))
            Assert-True ($livePoint.X -ge 0 -and ($livePoint.X + $ctx.RouteUi['left'].RenderLive2D.Width) -le $ctx.RouteUi['left'].Card.ClientSize.Width) 'scaled side Live2D switch fits its card'
            $shot = Join-Path $script:ArtifactDir 'config-gui-scaled-simulated.png'
            $null = Save-GdFormScreenshot -Context $ctx -Path $shot
            Assert-ScreenshotMatchesForm -Context $ctx -Path $shot -Name 'config-gui-scaled-simulated.png'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            foreach ($font in $testFonts) { try { $font.Dispose() } catch { } }
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: Other settings keeps only restore and diagnostics' {
            $ini = New-TestFile 'form-other.ini' "[display]`r`nWidth=1920`r`nHeight=1080`r`nRefresh=120`r`nAnimationTiming=1`r`nNoteSmoothing=0`r`nDiagnostics=1`r`n`r`n[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=\\.\DISPLAY1`r`nWidth=0`r`nHeight=0`r`n"
            $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            $ctx.Controls.Tabs.SelectedIndex = 1
            [System.Windows.Forms.Application]::DoEvents()
            $other = $ctx.Controls.Tabs.TabPages[1]
            Assert-Equal $other.Text 'Other settings' 'remaining page is named Other settings'
            Assert-True $other.Contains($ctx.Controls.RestoreRenderingDefaults) 'restore action stays on Other settings'
            Assert-True $other.Contains($ctx.Controls.Diagnostics) 'diagnostics stays on Other settings'
            Assert-True (-not $ctx.Controls.ContainsKey('NotesLabel')) 'the Notes paragraph is gone'
            $otherGroups = @(Get-TestDescendants -Parent $other | Where-Object { $_ -is [System.Windows.Forms.GroupBox] })
            Assert-Equal $otherGroups.Count 2 'Other settings keeps two groups only'
            Assert-Equal @($otherGroups | Where-Object { $_.Text -eq 'Notes' }).Count 0 'no Notes group remains'
            $otherLabels = @(Get-TestDescendants -Parent $other | Where-Object { $_ -is [System.Windows.Forms.Label] })
            Assert-Equal $otherLabels.Count 0 'Other settings has no descriptive paragraphs'
            Assert-True (-not $other.Contains($ctx.Controls.Refresh)) 'Other settings does not duplicate refresh'
            Assert-True (-not $other.Contains($ctx.Controls.AnimationTiming)) 'Other settings does not duplicate animation timing'
            Assert-True (-not $other.Contains($ctx.Controls.NoteSmoothing)) 'Other settings does not duplicate note smoothing'
            Assert-True (-not $other.Contains($ctx.Controls.Resolution)) 'Other settings does not duplicate the resolution'
            Assert-True (-not $other.Contains($ctx.RouteUi['main'].Card)) 'output cards are not on Other settings'
            Assert-True (-not $other.Contains($ctx.Controls.DisableLive2D)) 'legacy toggles are not on Other settings'
            $mainCard = $ctx.RouteUi['main'].Card
            foreach ($movedControl in @($ctx.Controls.Resolution, $ctx.Controls.Refresh, $ctx.Controls.AnimationTiming, $ctx.Controls.NoteSmoothing)) {
                Assert-True ($mainCard.Contains($movedControl)) 'main card holds every main-render control'
            }
            Assert-True (-not $mainCard.Contains($ctx.Controls.Diagnostics)) 'diagnostics is not in the main card'
            Assert-True $ctx.Controls.Refresh.Enabled 'refresh is editable after the move'
            Assert-True $ctx.Controls.AnimationTiming.Enabled 'animation timing is editable after the move'
            Assert-True $ctx.Controls.NoteSmoothing.Enabled 'note smoothing is editable after the move'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: external edit is warned about and not overwritten' {
            $ini = New-TestFile 'form-conflict.ini' "[display]`r`nRefresh=120`r`n[outputs]`r`nEnabled=0`r`n"
            $monitors = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true))
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            [System.IO.File]::AppendAllText($ini, "; external edit`r`n", [System.Text.Encoding]::ASCII)
            $before = Get-BytesKey ([System.IO.File]::ReadAllBytes($ini))
            $ctx.Controls.SaveButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx.Messages.Count -ge 1) 'non-interactive save reports conflict'
            Assert-Equal (Get-BytesKey ([System.IO.File]::ReadAllBytes($ini))) $before 'external file untouched'
            $ctx.Controls.ReloadButton.PerformClick()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True (Test-Path -LiteralPath $ini) 'reload after conflict works'
            $ctx.AllowClose = $true
            $ctx.Form.Close()
            $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: single and zero monitor inventories do not crash' {
            $ini = New-TestFile 'form-inventory.ini' "[outputs]`r`nEnabled=1`r`nMissingMonitor=disable`r`n[output.main]`r`nEnabled=1`r`nMonitor=primary`r`n"
            $single = @((New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#ONE#1' 'Only Panel' 0 0 1920 1080 $true))
            $ctx = New-TestForm -ConfigPath $ini -Monitors $single
            $ctx.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx.RouteUi['main'].MonitorCombo.Items.Count -ge 2) 'single monitor choices'
            Assert-True ($ctx.Model.View.RoutedCount -eq 1) 'single monitor route'
            $ctx.AllowClose = $true; $ctx.Form.Close(); $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
            $ctx2 = New-TestForm -ConfigPath $ini -Monitors @()
            $ctx2.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            Assert-True ($ctx2.RouteUi['main'].MonitorCombo.Items.Count -ge 1) 'zero monitor choices'
            Assert-True ($ctx2.Model.Validation.Warnings.Count -ge 1) 'zero monitor warning'
            $ctx2.AllowClose = $true; $ctx2.Form.Close(); $ctx2.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }

        Invoke-Test 'actual form: identify overlay geometry and non-interactive dismissal' {
            $ini = New-TestFile 'form-identify.ini' "[display]`r`nRefresh=120`r`n"
            $monitors = @(
                (New-TestMonitor '\\.\DISPLAY1' '\\?\DISPLAY#AAA#1' 'Main Panel' 0 0 1920 1080 $true),
                (New-TestMonitor '\\.\DISPLAY2' '\\?\DISPLAY#BBB#2' 'Side Panel' 1920 0 1080 1920 $false)
            )
            $ctx = New-TestForm -ConfigPath $ini -Monitors $monitors
            $overlay = New-GdIdentifyOverlay -Context $ctx -Monitor $monitors[1]
            Assert-Equal $overlay.Left 1920 'overlay left'
            Assert-Equal $overlay.Top 0 'overlay top'
            Assert-Equal $overlay.Width 1080 'overlay width'
            Assert-Equal $overlay.Height 1920 'overlay height'
            $overlay.Dispose()
            Show-GdIdentifyOverlays -Context $ctx
            Assert-True ($ctx.Messages.Count -ge 1) 'non-interactive identify records a message'
            Assert-Equal @($ctx.IdentifyOverlays).Count 0 'no overlay window left open'
            $ctx.AllowClose = $true; $ctx.Form.Close(); $ctx.Form.Dispose()
            [System.Windows.Forms.Application]::DoEvents()
        }
    }
} finally {
    Close-TestForms
    if (-not $KeepArtifacts) {
        # Keep screenshots and REPORT, remove transient test files only.
        try { Remove-TestTree -Path $script:TestDir } catch { Write-Host ("cleanup skipped: " + $_.Exception.Message) -ForegroundColor Yellow }
    }
}

Write-Host ''
Write-Host ("RESULT: {0} passed, {1} failed" -f $script:Pass, $script:Fail) -ForegroundColor $(if ($script:Fail -eq 0) { 'Green' } else { 'Red' })
if ($script:Failures.Count -gt 0) {
    Write-Host 'Failures:' -ForegroundColor Red
    foreach ($failure in $script:Failures) { Write-Host " - $failure" -ForegroundColor Red }
}
if ($script:Fail -gt 0) { exit 1 }
exit 0
