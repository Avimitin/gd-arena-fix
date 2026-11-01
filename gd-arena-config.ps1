#requires -Version 5.1
<#
    gd-arena-config.ps1
    Friendly Windows PowerShell 5.1 configuration editor for gd-arena-fix.

    Run directly, double-click gd-arena-config.cmd, or:
        powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File .\gd-arena-config.ps1

    Optional:
        -ConfigPath <path>   edit a specific INI (default: gd-arena-fix.ini beside this script)

    The GUI never starts the game. Routing and display changes are restart-applied.
    This file contains the WinForms layer; GdArenaConfig.Core.ps1 contains the
    parser, validator, save planner and monitor-resolution logic used by tests.
#>
param(
    [string]$ConfigPath = '',
    [switch]$NoGui,
    [switch]$NonInteractive,
    [string]$ScreenshotPath = ''
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$script:GdGuiVersion = '1.2.0'
$script:GdScriptRoot = $PSScriptRoot
if ([string]::IsNullOrEmpty($script:GdScriptRoot)) { $script:GdScriptRoot = (Get-Location).Path }
$script:GdCorePath = Join-Path $script:GdScriptRoot 'GdArenaConfig.Core.ps1'
if (-not (Test-Path -LiteralPath $script:GdCorePath -PathType Leaf)) {
    throw "GdArenaConfig.Core.ps1 is missing beside gd-arena-config.ps1. Keep the GUI files together."
}
. $script:GdCorePath

$script:GdWinFormsReady = $false
$script:GdUiFonts = @()

function Initialize-GdWinForms {
    if ($script:GdWinFormsReady) { return }
    Add-Type -AssemblyName System.Windows.Forms -ErrorAction Stop
    Add-Type -AssemblyName System.Drawing -ErrorAction Stop
    if (-not ('GdComboEntry' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
public sealed class GdComboEntry
{
    public string Label;
    public string Value;
    public string Kind;
    public bool Available;
    public object Tag;
    public GdComboEntry(string label, string value, string kind, bool available, object tag)
    {
        Label = label;
        Value = value;
        Kind = kind;
        Available = available;
        Tag = tag;
    }
    public override string ToString() { return Label; }
}
'@ -Language CSharp -ErrorAction Stop
    }
    try { Enable-GdDpiAwareness | Out-Null } catch { }
    [System.Windows.Forms.Application]::EnableVisualStyles()
    [System.Windows.Forms.Application]::SetCompatibleTextRenderingDefault($false)
    $script:GdWinFormsReady = $true
}

function Get-GdColor {
    param([string]$Html)
    return [System.Drawing.ColorTranslator]::FromHtml($Html)
}

function New-GdUiFont {
    param([double]$Size, [System.Drawing.FontStyle]$Style = [System.Drawing.FontStyle]::Regular)
    $font = New-Object System.Drawing.Font('Segoe UI', [float]$Size, $Style, [System.Drawing.GraphicsUnit]::Point)
    $script:GdUiFonts += $font
    return $font
}

function Get-GdUiPalette {
    return @{
        Text = (Get-GdColor '#20242C')
        Muted = (Get-GdColor '#5C6472')
        Faint = (Get-GdColor '#8A93A3')
        Accent = (Get-GdColor '#2D6CDF')
        AccentDark = (Get-GdColor '#1F4FA8')
        Background = (Get-GdColor '#F4F6FA')
        Panel = (Get-GdColor '#FFFFFF')
        Border = (Get-GdColor '#D3D9E3')
        Warning = (Get-GdColor '#9A5B00')
        WarningBack = (Get-GdColor '#FFF4E0')
        Error = (Get-GdColor '#B3261E')
        ErrorBack = (Get-GdColor '#FDECEA')
        Info = (Get-GdColor '#1F4FA8')
        InfoBack = (Get-GdColor '#EAF2FF')
        Success = (Get-GdColor '#256B3B')
    }
}

function New-GdLabel {
    param(
        [string]$Text = '',
        [System.Drawing.Font]$Font = $null,
        [System.Drawing.Color]$Color = [System.Drawing.Color]::Empty,
        [bool]$AutoSize = $true,
        [int]$MaximumWidth = 0
    )
    $label = New-Object System.Windows.Forms.Label
    $label.Text = $Text
    $label.AutoSize = $AutoSize
    if ($null -ne $Font) { $label.Font = $Font }
    if ($Color -ne [System.Drawing.Color]::Empty) { $label.ForeColor = $Color }
    if ($MaximumWidth -gt 0) {
        $label.MaximumSize = New-Object System.Drawing.Size($MaximumWidth, 0)
        $label.AutoSize = $true
    }
    $label.Margin = New-Object System.Windows.Forms.Padding(0, 0, 0, 4)
    return $label
}

function New-GdButton {
    param([string]$Text, [System.Drawing.Font]$Font = $null, [int]$Width = 0)
    $button = New-Object System.Windows.Forms.Button
    $button.Text = $Text
    $button.AutoSize = $true
    $button.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $button.MinimumSize = New-Object System.Drawing.Size(88, 30)
    if ($Width -gt 0) {
        $button.AutoSize = $false
        $button.Width = $Width
        $button.Height = 30
    }
    if ($null -ne $Font) { $button.Font = $Font }
    $button.Margin = New-Object System.Windows.Forms.Padding(4, 3, 4, 3)
    $button.UseVisualStyleBackColor = $true
    return $button
}

function New-GdTextBox {
    param([string]$Text = '', [int]$Width = 76)
    $box = New-Object System.Windows.Forms.TextBox
    $box.Text = $Text
    $box.Width = $Width
    $box.Margin = New-Object System.Windows.Forms.Padding(3, 2, 10, 2)
    return $box
}

function New-GdCheckBox {
    param([string]$Text, [System.Drawing.Font]$Font = $null)
    $check = New-Object System.Windows.Forms.CheckBox
    $check.Text = $Text
    $check.AutoSize = $true
    $check.Margin = New-Object System.Windows.Forms.Padding(0, 3, 12, 3)
    if ($null -ne $Font) { $check.Font = $Font }
    return $check
}

function New-GdRadioButton {
    param([string]$Text)
    $radio = New-Object System.Windows.Forms.RadioButton
    $radio.Text = $Text
    $radio.AutoSize = $true
    $radio.Margin = New-Object System.Windows.Forms.Padding(0, 3, 14, 3)
    return $radio
}

function New-GdComboBox {
    param([int]$Width = 260, [bool]$DropDownList = $true)
    $combo = New-Object System.Windows.Forms.ComboBox
    $combo.Width = $Width
    $combo.DropDownStyle = $(if ($DropDownList) { [System.Windows.Forms.ComboBoxStyle]::DropDownList } else { [System.Windows.Forms.ComboBoxStyle]::DropDown })
    $combo.IntegralHeight = $false
    $combo.MaxDropDownItems = 14
    $combo.Margin = New-Object System.Windows.Forms.Padding(3, 2, 6, 2)
    return $combo
}

function New-GdFlow {
    param([System.Windows.Forms.FlowDirection]$Direction = [System.Windows.Forms.FlowDirection]::LeftToRight, [bool]$Wrap = $true)
    $flow = New-Object System.Windows.Forms.FlowLayoutPanel
    $flow.FlowDirection = $Direction
    $flow.WrapContents = $Wrap
    $flow.AutoSize = $true
    $flow.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $flow.Margin = New-Object System.Windows.Forms.Padding(0)
    return $flow
}

function New-GdGroupBox {
    param([string]$Text, [System.Drawing.Font]$Font = $null, [System.Drawing.Color]$Color = [System.Drawing.Color]::Empty)
    $group = New-Object System.Windows.Forms.GroupBox
    $group.Text = $Text
    $group.AutoSize = $true
    $group.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $group.Dock = [System.Windows.Forms.DockStyle]::Top
    $group.Padding = New-Object System.Windows.Forms.Padding(12, 8, 12, 10)
    $group.Margin = New-Object System.Windows.Forms.Padding(0, 0, 0, 12)
    $group.BackColor = [System.Drawing.Color]::White
    if ($null -ne $Font) { $group.Font = $Font }
    $captionHeight = $group.Font.Height + 8
    $group.Padding = New-Object System.Windows.Forms.Padding(12, $captionHeight, 12, 10)
    if ($Color -ne [System.Drawing.Color]::Empty) { $group.ForeColor = $Color }
    return $group
}

function Get-GdRouteField {
    param($Route, [string]$Name)
    return $Route.$Name
}

function Get-GdFieldDefaultText {
    param($Field)
    switch ($Field.Kind) {
        'bool' { return $(if ([bool]$Field.Default) { '1' } else { '0' }) }
        'display-bool' { return $(if ([bool]$Field.Default) { '1' } else { '0' }) }
        'selector' { return '' }
        'missing' { return [string]$Field.Default }
        'fit' { return [string]$Field.Default }
        default { return (Gd-FormatInvariant $Field.Default) }
    }
}

function Get-GdFieldUiText {
    param($Field)
    if ($Field.Present -and $null -ne $Field.Raw) { return [string]$Field.Raw }
    return (Get-GdFieldDefaultText $Field)
}

function Set-GdFieldFromUi {
    param($Field, [string]$Text, [switch]$EmptyMeansAbsent)
    if ($EmptyMeansAbsent -and [string]::IsNullOrEmpty($Text)) {
        $Field.Raw = $null
        $Field.Present = $false
        $Field.Touched = $true
        return
    }
    $Field.Raw = [string]$Text
    $Field.Touched = $true
    $defaultText = Get-GdFieldDefaultText $Field
    $Field.Present = [bool]($Field.OriginalPresent -or ($Text -cne $defaultText))
}

function New-GdComboEntry {
    param([string]$Label, [string]$Value, [string]$Kind = '', [bool]$Available = $true, $Tag = $null)
    return New-Object GdComboEntry -ArgumentList $Label, $Value, $Kind, $Available, $Tag
}

function Get-GdComboMaxLabelWidth {
    # A DropDownList clips its closed-state caption without a layout error, and
    # measured text can be wider than a fixed design width in this process's
    # WinForms font/DPI context. Size these combos from their own labels.
    param($Combo)
    $maximum = 0
    foreach ($item in $Combo.Items) {
        if ($null -eq $item) { continue }
        $label = [string]$item.Label
        if ([string]::IsNullOrEmpty($label)) { continue }
        $width = [System.Windows.Forms.TextRenderer]::MeasureText($label, $Combo.Font).Width
        if ($width -gt $maximum) { $maximum = $width }
    }
    return $maximum
}

function Get-GdSelectedComboValue {
    param($Combo)
    if ($null -eq $Combo.SelectedItem) { return $null }
    return [string]$Combo.SelectedItem.Value
}

# ---------------------------------------------------------------------------
# Model <-> controls
# ---------------------------------------------------------------------------

function Update-GdRouteMonitorChoices {
    param($Context, $Route, $Ui)
    if ($null -eq $Ui.MonitorCombo) { return }
    $choices = Get-GdMonitorChoices -Monitors $Context.Monitors -SavedSelector $Route.Monitor.Value -AllowEmpty $true
    $Ui.MonitorCombo.DropDownWidth = 760
    $Ui.MonitorCombo.BeginUpdate()
    try {
        $Ui.MonitorCombo.Items.Clear()
        foreach ($choice in @($choices.Items)) {
            $label = $choice.Label
            if ($choice.Kind -eq 'empty') { $label = 'No monitor selected' }
            if ($choice.Kind -eq 'unavailable' -and $Context.Model.Routing.MissingMonitor.Value -eq 'primary' -and $Route.Enabled.Value) {
                $label += ' — runtime will use the primary display'
            }
            if ($choice.Kind -eq 'invalid') { $label = 'Invalid saved selector — choose a display' }
            $entry = New-GdComboEntry -Label $label -Value ([string]$choice.Value) -Kind ([string]$choice.Kind) -Available ([bool]$choice.Available) -Tag $choice.Monitor
            $Ui.MonitorCombo.Items.Add($entry) | Out-Null
        }
        $index = -1
        for ($i = 0; $i -lt $Ui.MonitorCombo.Items.Count; $i++) {
            if ([string]$Ui.MonitorCombo.Items[$i].Value -ceq [string]$choices.Selected) { $index = $i; break }
        }
        if ($index -lt 0 -and $Ui.MonitorCombo.Items.Count -gt 0) { $index = 0 }
        $Ui.MonitorCombo.SelectedIndex = $index
    } finally {
        $Ui.MonitorCombo.EndUpdate()
    }
}

function Set-GdMissingPolicyChoices {
    param($Context)
    $combo = $Context.Controls.MissingPolicy
    $combo.BeginUpdate()
    try {
        $combo.Items.Clear()
        $combo.Items.Add((New-GdComboEntry -Label 'Keep output off' -Value 'disable' -Kind 'disable')) | Out-Null
        $combo.Items.Add((New-GdComboEntry -Label 'Use primary monitor' -Value 'primary' -Kind 'primary')) | Out-Null
        $current = $Context.Model.Routing.MissingMonitor
        if (-not $current.Valid) {
            $raw = $(if ($current.Present) { $current.Raw } else { '' })
            $combo.Items.Add((New-GdComboEntry -Label "Invalid saved value: $raw" -Value $raw -Kind 'invalid' -Available $false)) | Out-Null
        }
        $target = $(if ($current.Valid) { [string]$current.Value } else { [string]$current.Raw })
        for ($i = 0; $i -lt $combo.Items.Count; $i++) {
            if ([string]$combo.Items[$i].Value -ceq $target) { $combo.SelectedIndex = $i; break }
        }
    } finally {
        $combo.EndUpdate()
    }
}

function Set-GdModeChoices {
    # Two normal choices only, mapped 1:1 to [outputs] Enabled. A saved value
    # that is not 0/1 stays visible as an inert entry until the user picks a
    # mode; nothing is normalized in the model or on disk before that.
    param($Context)
    $combo = $Context.Controls.ModeCombo
    if ($null -eq $combo) { return }
    $field = $Context.Model.Routing.Enabled
    $wasSuppress = $Context.Suppress
    $Context.Suppress = $true
    try {
        $combo.BeginUpdate()
        try {
            $combo.Items.Clear()
            $combo.Items.Add((New-GdComboEntry -Label 'Custom layout' -Value '1' -Kind '1')) | Out-Null
            $combo.Items.Add((New-GdComboEntry -Label 'Game controlled' -Value '0' -Kind '0')) | Out-Null
            if (-not $field.Valid) {
                $raw = $(if ($field.Present) { [string]$field.Raw } else { '' })
                if ($raw.Length -gt 24) { $raw = $raw.Substring(0, 24) + '…' }
                $combo.Items.Add((New-GdComboEntry -Label "Invalid saved value: $raw" -Value ([string]$field.Raw) -Kind 'invalid' -Available $false)) | Out-Null
            }
            $target = $(if ($field.Valid) { $(if ($field.Value) { '1' } else { '0' }) } else { [string]$field.Raw })
            $combo.SelectedIndex = -1
            for ($i = 0; $i -lt $combo.Items.Count; $i++) {
                if ([string]$combo.Items[$i].Value -ceq $target) { $combo.SelectedIndex = $i; break }
            }
            if ($combo.SelectedIndex -lt 0 -and $combo.Items.Count -gt 0) { $combo.SelectedIndex = 0 }
            # Never clip the closed caption, including the invalid-value entry.
            $combo.Width = [System.Math]::Max(190, ((Get-GdComboMaxLabelWidth -Combo $combo) + 40))
        } finally {
            $combo.EndUpdate()
        }
    } finally {
        $Context.Suppress = $wasSuppress
    }
}

function Set-GdFitChoices {
    param($Combo, $Field)
    $Combo.BeginUpdate()
    try {
        $Combo.Items.Clear()
        $Combo.Items.Add((New-GdComboEntry -Label 'Keep aspect ratio' -Value 'contain' -Kind 'contain')) | Out-Null
        $Combo.Items.Add((New-GdComboEntry -Label 'Stretch' -Value 'stretch' -Kind 'stretch')) | Out-Null
        if (-not $Field.Valid) {
            $Combo.Items.Add((New-GdComboEntry -Label "Invalid saved value: $($Field.Raw)" -Value ([string]$Field.Raw) -Kind 'invalid' -Available $false)) | Out-Null
        }
        $target = $(if ($Field.Valid) { [string]$Field.Value } else { [string]$Field.Raw })
        for ($i = 0; $i -lt $Combo.Items.Count; $i++) {
            if ([string]$Combo.Items[$i].Value -ieq $target) { $Combo.SelectedIndex = $i; break }
        }
    } finally {
        $Combo.EndUpdate()
    }
}

function Set-GdResolutionChoices {
    param($Context)
    $combo = $Context.Controls.Resolution
    if ($null -eq $combo) { return }
    $display = $Context.Model.Display
    $combo.BeginUpdate()
    try {
        $combo.Items.Clear()
        foreach ($resolution in $script:GdSupportedResolutions) {
            $label = [string]$resolution.Label
            if (-not [string]::IsNullOrEmpty([string]$resolution.Note)) {
                $label += ' — ' + [string]$resolution.Note
            }
            $combo.Items.Add((New-GdComboEntry -Label $label -Value "$($resolution.Width)x$($resolution.Height)" -Kind 'resolution')) | Out-Null
        }
        $currentValue = "$($display.Width.Value)x$($display.Height.Value)"
        $valid = ($display.Width.Valid -and $display.Height.Valid)
        if (-not $valid) {
            $rawW = $(if ($display.Width.Present) { $display.Width.Raw } else { '(default)' })
            $rawH = $(if ($display.Height.Present) { $display.Height.Raw } else { '(default)' })
            $combo.Items.Add((New-GdComboEntry -Label "Unsupported saved resolution: $rawW × $rawH — choose one below" -Value 'invalid' -Kind 'invalid' -Available $false)) | Out-Null
            $combo.SelectedIndex = $combo.Items.Count - 1
        } else {
            for ($i = 0; $i -lt $combo.Items.Count; $i++) {
                if ([string]$combo.Items[$i].Value -ceq $currentValue) { $combo.SelectedIndex = $i; break }
            }
        }
    } finally {
        $combo.EndUpdate()
    }
}

function Set-GdAnimationChoices {
    param($Context)
    $combo = $Context.Controls.AnimationTiming
    $field = $Context.Model.Display.AnimationTiming
    $combo.BeginUpdate()
    try {
        $combo.Items.Clear()
        $combo.Items.Add((New-GdComboEntry -Label '0 — Original timing (Game default)' -Value '0' -Kind '0')) | Out-Null
        $combo.Items.Add((New-GdComboEntry -Label '1 — Correct supported animation and effect speed' -Value '1' -Kind '1')) | Out-Null
        $combo.Items.Add((New-GdComboEntry -Label '2 — Also smooth supported movement and fades' -Value '2' -Kind '2')) | Out-Null
        if (-not $field.Valid) {
            $combo.Items.Add((New-GdComboEntry -Label "Invalid saved value: $($field.Raw) — choose 0, 1 or 2" -Value 'invalid' -Kind 'invalid' -Available $false)) | Out-Null
            $combo.SelectedIndex = $combo.Items.Count - 1
        } else {
            for ($i = 0; $i -lt $combo.Items.Count; $i++) {
                if ([string]$combo.Items[$i].Value -ceq [string]$field.Value) { $combo.SelectedIndex = $i; break }
            }
        }
        # Keep the longest option fully readable in the closed state.
        $combo.Width = [System.Math]::Max(430, ((Get-GdComboMaxLabelWidth -Combo $combo) + 56))
    } finally {
        $combo.EndUpdate()
    }
}

function Sync-GdRouteModeControls {
    param($Context, $Route, $Ui)
    $isFull = ($Route.Width.Value -eq 0 -and $Route.Height.Value -eq 0)
    $wasSuppress = $Context.Suppress
    $Context.Suppress = $true
    try {
        if ($isFull) {
            $Ui.FullRadio.Checked = $true
        } else {
            $Ui.CustomRadio.Checked = $true
        }
        $Ui.WidthText.Enabled = (-not $isFull) -and $Context.Model.Routing.Enabled.Value
        $Ui.HeightText.Enabled = (-not $isFull) -and $Context.Model.Routing.Enabled.Value
    } finally {
        $Context.Suppress = $wasSuppress
    }
}

function Update-GdRouteVisuals {
    param($Context, $Route, $Ui)
    $masterOn = ($Context.Model.Routing.Enabled.Valid -and $Context.Model.Routing.Enabled.Value)
    # The main card keeps its render resolution usable in legacy mode: the
    # main render still exists when routing is off. Route-only controls in the
    # same card stay disabled like the other cards.
    if ($Ui.HasResolution) {
        $Ui.Card.Enabled = $true
        foreach ($control in @($Ui.EnabledCheck, $Ui.MonitorCombo, $Ui.FullRadio, $Ui.CustomRadio, $Ui.XText, $Ui.YText, $Ui.FitCombo)) {
            $control.Enabled = $masterOn
        }
        $Ui.ResolutionCombo.Enabled = $true
        # These are main-render settings, not route fields: like the render
        # resolution they stay usable in legacy mode and while the route is off.
        foreach ($control in @($Ui.RefreshText, $Ui.AnimationCombo, $Ui.NoteSmoothing)) {
            if ($null -ne $control) { $control.Enabled = $true }
        }
    } else {
        $Ui.Card.Enabled = $masterOn
        $Ui.EnabledCheck.Enabled = $masterOn
    }
    if ($masterOn) {
        if ($Route.Enabled.Value) {
            $Ui.StateLabel.Text = 'ON'
            $Ui.StateLabel.ForeColor = $Context.Palette.Success
        } else {
            $Ui.StateLabel.Text = 'OFF'
            $Ui.StateLabel.ForeColor = $Context.Palette.Muted
        }
    } else {
        # Game controlled: the saved value is kept but not applied.
        $Ui.StateLabel.Text = $(if ($Route.Enabled.Value) { 'ON' } else { 'OFF' })
        $Ui.StateLabel.ForeColor = $Context.Palette.Faint
    }
    Sync-GdRouteModeControls -Context $Context -Route $Route -Ui $Ui

    if ($null -ne $Ui.RenderLive2D) {
        # A saved character preference, not an output switch: it stays editable
        # while this output is off so RenderLive2D=0 can be stored without
        # opening either side. It never turns an output on, and it is inactive
        # in game-controlled mode like the rest of the card.
        $Ui.RenderLive2D.Enabled = $masterOn
    }

    $messages = @()
    $severity = 'None'
    foreach ($entry in @($Context.Model.Validation.Errors)) {
        if ($entry.Role -eq $Route.Key) { $messages += $entry.Message; $severity = 'Error' }
    }
    foreach ($entry in @($Context.Model.Validation.Warnings)) {
        if ($entry.Role -eq $Route.Key) {
            $messages += $entry.Message
            if ($severity -ne 'Error') { $severity = 'Warning' }
        }
    }
    $viewRoute = $null
    if ($null -ne $Context.Model.View) {
        foreach ($candidate in @($Context.Model.View.Routes)) {
            if ($candidate.Key -eq $Route.Key) { $viewRoute = $candidate; break }
        }
    }
    if ($null -ne $viewRoute -and -not [string]::IsNullOrEmpty($viewRoute.IssueText)) {
        if ($messages -notcontains $viewRoute.IssueText) { $messages += $viewRoute.IssueText }
        if ($severity -eq 'None') { $severity = 'Warning' }
    }
    if ($messages.Count -gt 0) {
        $Ui.WarningLabel.Text = ($messages | Select-Object -First 2) -join "`r`n"
        $Ui.WarningLabel.ForeColor = $(if ($severity -eq 'Error') { $Context.Palette.Error } else { $Context.Palette.Warning })
        $Ui.WarningLabel.BackColor = $(if ($severity -eq 'Error') { $Context.Palette.ErrorBack } else { $Context.Palette.WarningBack })
        $Ui.WarningLabel.Visible = $true
    } else {
        $Ui.WarningLabel.Text = ''
        $Ui.WarningLabel.Visible = $false
    }
    Resize-GdRouteCard -Context $Context -Route $Route -Ui $Ui
}

function Populate-GdControls {
    param($Context)
    $wasSuppress = $Context.Suppress
    $Context.Suppress = $true
    try {
        $model = $Context.Model
        $display = $model.Display
        Set-GdResolutionChoices -Context $Context
        $Context.Controls.Refresh.Text = (Get-GdFieldUiText $display.Refresh)
        $Context.Controls.DisableLive2D.Checked = [bool]$display.DisableLive2D.Value
        $Context.Controls.DisableSideCompositing.Checked = [bool]$display.DisableSideCompositing.Value
        $Context.Controls.NoteSmoothing.Checked = [bool]$display.NoteSmoothing.Value
        $Context.Controls.Diagnostics.Checked = [bool]$display.Diagnostics.Value
        Set-GdAnimationChoices -Context $Context

        Set-GdModeChoices -Context $Context
        Set-GdMissingPolicyChoices -Context $Context
        $Context.Controls.MissingPolicy.Enabled = [bool]$model.Routing.Enabled.Value

        foreach ($definition in $script:GdRoleDefinitions) {
            $route = $model.Routing.Routes[$definition.Key]
            $ui = $Context.RouteUi[$definition.Key]
            $ui.EnabledCheck.Checked = [bool]$route.Enabled.Value
            $ui.XText.Text = (Get-GdFieldUiText $route.X)
            $ui.YText.Text = (Get-GdFieldUiText $route.Y)
            $ui.WidthText.Text = (Get-GdFieldUiText $route.Width)
            $ui.HeightText.Text = (Get-GdFieldUiText $route.Height)
            Set-GdFitChoices -Combo $ui.FitCombo -Field $route.Fit
            Update-GdRouteMonitorChoices -Context $Context -Route $route -Ui $ui
            Sync-GdRouteModeControls -Context $Context -Route $route -Ui $ui
            if ($route.HasRenderLive2D) {
                $ui.RenderLive2D.Checked = [bool]$route.RenderLive2D.Value
            }
        }
        Update-GdSideControls -Context $Context
    } finally {
        $Context.Suppress = $wasSuppress
    }
}

function Update-GdSideControls {
    param($Context)
    $masterOn = ($Context.Model.Routing.Enabled.Valid -and $Context.Model.Routing.Enabled.Value)
    $legacyOn = -not $masterOn
    $Context.Controls.DisableLive2D.Enabled = $legacyOn
    $Context.Controls.DisableSideCompositing.Enabled = $legacyOn
    # The [display] disables only apply to the game's own windows, so the group
    # exists only in Game controlled mode. A TableLayoutPanel still reserves
    # the cell of an invisible child, so the row is also fixed to zero height;
    # otherwise the header keeps a blank band above the cards.
    $legacyGroup = $Context.Controls.LegacyGroup
    if ($null -ne $legacyGroup) {
        # Compare against the editor's own state, not Control.Visible: before
        # the form is shown that getter is false for every child, which would
        # skip clearing the initial visible bit.
        $changed = ($null -eq $Context.LegacyVisible -or [bool]$Context.LegacyVisible -ne $legacyOn)
        $legacyGroup.Visible = $legacyOn
        if ($changed) {
            $Context.LegacyVisible = $legacyOn
            if ($null -ne $Context.Controls.RoutingLayout) { $Context.Controls.RoutingLayout.PerformLayout() }
            if ($null -ne $Context.Controls.RoutingPanel) { $Context.Controls.RoutingPanel.PerformLayout() }
            if ($null -ne $Context.Controls.OutputRoot) { $Context.Controls.OutputRoot.PerformLayout() }
            if ($null -ne $Context.Controls.OutputTab) { $Context.Controls.OutputTab.PerformLayout() }
        }
    }
}

function Update-GdHeaderSize {
    # Size the white header band to its visible content only. The content is a
    # TopDown FlowLayoutPanel, which excludes invisible children, so hiding
    # the Game windows group (or the notice) leaves no blank space. The
    # content height is read from the laid-out children because a wrapping
    # row can be taller than its unconstrained preferred size.
    param($Context)
    $panel = $Context.Controls.RoutingPanel
    $layout = $Context.Controls.RoutingLayout
    if ($null -eq $panel -or $null -eq $layout) { return }
    $layout.PerformLayout()
    $content = 0
    foreach ($child in @($layout.Controls)) {
        if (-not $child.Visible) { continue }
        $bottom = [int]$child.Bottom + [int]$child.Margin.Bottom
        if ($bottom -gt $content) { $content = $bottom }
    }
    if ($content -lt 1) { $content = [int]$layout.Height }
    $target = $content + $panel.Padding.Vertical
    if ($panel.Height -ne $target) { $panel.Height = $target }
}

function Update-GdNotice {
    param($Context)
    $notice = $Context.Model.Validation.Notice
    $label = $Context.Controls.NoticeLabel
    if ($notice -eq 'alloff') {
        $label.Text = 'All outputs are off.'
        $label.BackColor = $Context.Palette.InfoBack
        $label.ForeColor = $Context.Palette.Info
        $label.Visible = $true
    } elseif ($notice -eq 'mainoff') {
        $label.Text = 'Main output is off.'
        $label.BackColor = $Context.Palette.InfoBack
        $label.ForeColor = $Context.Palette.Info
        $label.Visible = $true
    } else {
        $label.Text = ''
        $label.Visible = $false
    }
}

function Update-GdValidationUi {
    param($Context)
    $provider = $Context.ErrorProvider
    foreach ($control in @($Context.ControlMap.Values | Select-Object -Unique)) {
        if ($null -ne $control) { $provider.SetError($control, '') }
    }
    $errors = @($Context.Model.Validation.Errors)
    $warnings = @($Context.Model.Validation.Warnings)
    foreach ($entry in $errors + $warnings) {
        if ($Context.ControlMap.ContainsKey($entry.ControlKey)) {
            $control = $Context.ControlMap[$entry.ControlKey]
            if ($null -ne $control) {
                $provider.SetIconAlignment($control, [System.Windows.Forms.ErrorIconAlignment]::MiddleRight)
                $provider.SetError($control, $entry.Message)
            }
        }
    }
    if ($errors.Count -gt 0) {
        $text = ($errors | Select-Object -First 3 | ForEach-Object { $_.Message }) -join "`r`n"
        if ($errors.Count -gt 3) { $text += "`r`n…and $($errors.Count - 3) more validation error(s)." }
        $Context.Controls.ValidationLabel.Text = $text
        $Context.Controls.ValidationLabel.ForeColor = $Context.Palette.Error
        $Context.Controls.ValidationLabel.BackColor = $Context.Palette.ErrorBack
        $Context.Controls.ValidationLabel.Visible = $true
    } elseif ($warnings.Count -gt 0) {
        $text = ($warnings | Select-Object -First 2 | ForEach-Object { $_.Message }) -join "`r`n"
        if ($warnings.Count -gt 2) { $text += "`r`n…and $($warnings.Count - 2) more warning(s)." }
        $Context.Controls.ValidationLabel.Text = $text
        $Context.Controls.ValidationLabel.ForeColor = $Context.Palette.Warning
        $Context.Controls.ValidationLabel.BackColor = $Context.Palette.WarningBack
        $Context.Controls.ValidationLabel.Visible = $true
    } else {
        $Context.Controls.ValidationLabel.Text = ''
        $Context.Controls.ValidationLabel.Visible = $false
    }
    $stateParts = @()
    if ($errors.Count -gt 0) { $stateParts += "$($errors.Count) error(s)" }
    if ($warnings.Count -gt 0) { $stateParts += "$($warnings.Count) warning(s)" }
    if ($stateParts.Count -eq 0) { $stateParts += 'No validation problems' }
    $Context.Controls.StatusValidation.Text = ($stateParts -join ', ')
    $Context.Controls.StatusValidation.ForeColor = $(if ($errors.Count -gt 0) { $Context.Palette.Error } elseif ($warnings.Count -gt 0) { $Context.Palette.Warning } else { $Context.Palette.Muted })
}

function Update-GdDirtyState {
    param($Context)
    $dirty = Test-GdModelDirty -Model $Context.Model -BaselineSnapshot $Context.BaselineSnapshot
    $Context.Dirty = $dirty
    $name = [System.IO.Path]::GetFileName($Context.Path)
    if ([string]::IsNullOrEmpty($name)) { $name = 'gd-arena-fix.ini' }
    $Context.Form.Text = "GITADORA Arena Fix — $name" + $(if ($dirty) { ' *' } else { '' })
    $Context.Controls.StatusPath.Text = $Context.Path
    $Context.Controls.StatusPath.ToolTipText = $Context.Path
    if ($dirty) {
        $Context.Controls.StatusState.Text = 'Unsaved changes'
        $Context.Controls.StatusState.ForeColor = $Context.Palette.Warning
    } else {
        $Context.Controls.StatusState.Text = 'Saved'
        $Context.Controls.StatusState.ForeColor = $Context.Palette.Muted
    }
}

function Update-GdBanner {
    param($Context)
    $envItems = @(Get-GdEnvironmentOverrides)
    $envText = ''
    if ($envItems.Count -gt 0) {
        $shown = @($envItems | Select-Object -First 4 | ForEach-Object { "$($_.Name)=$($_.Value)" })
        $envText = 'Active environment overrides take precedence (this editor does not change them): ' + ($shown -join '; ')
        if ($envItems.Count -gt 4) { $envText += "; …and $($envItems.Count - 4) more" }
    }
    $fileParts = @()
    if ($Context.Model.EncodingWarning) { $fileParts += $Context.Model.EncodingWarning }
    if ($Context.ExternalChanged) {
        $fileParts += 'The INI changed on disk after it was loaded. Reload before saving, or choose Save anyway to overwrite it explicitly.'
    }
    if ($Context.LoadNotice) { $fileParts += $Context.LoadNotice }
    $fileText = ($fileParts -join "`r`n")
    $wasSuppress = $Context.Suppress
    $Context.Suppress = $true
    try {
        if ([string]::IsNullOrEmpty($envText)) {
            $Context.Controls.EnvBanner.Visible = $false
        } else {
            $Context.Controls.EnvBanner.Text = $envText
            $Context.Controls.EnvBanner.Visible = $true
        }
        if ([string]::IsNullOrEmpty($fileText)) {
            $Context.Controls.FileBanner.Visible = $false
        } else {
            $Context.Controls.FileBanner.Text = $fileText
            $Context.Controls.FileBanner.Visible = $true
        }
        $Context.Controls.BannerPanel.Visible = ($Context.Controls.EnvBanner.Visible -or $Context.Controls.FileBanner.Visible)
    } finally {
        $Context.Suppress = $wasSuppress
    }
}

function Update-GdExternalState {
    param($Context)
    if ($null -eq $Context.Model -or -not $Context.Model.Exists) {
        $Context.ExternalChanged = $false
        Update-GdBanner -Context $Context
        return
    }
    if (Test-GdFileChanged -Fingerprint $Context.Model.Fingerprint -Path $Context.Path) {
        $Context.ExternalChanged = $true
    } else {
        $Context.ExternalChanged = $false
    }
    Update-GdBanner -Context $Context
}

function Update-GdUi {
    param($Context)
    if ($Context.Suppress) { return }
    $null = Update-GdModel -Model $Context.Model -Monitors $Context.Monitors
    Update-GdValidationUi -Context $Context
    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $Context.Model.Routing.Routes[$definition.Key]
        $ui = $Context.RouteUi[$definition.Key]
        Update-GdRouteVisuals -Context $Context -Route $route -Ui $ui
    }
    $masterOn = ($Context.Model.Routing.Enabled.Valid -and $Context.Model.Routing.Enabled.Value)
    $Context.Controls.MissingPolicy.Enabled = $masterOn
    Update-GdSideControls -Context $Context
    Update-GdNotice -Context $Context
    Update-GdHeaderSize -Context $Context
    Update-GdDirtyState -Context $Context
}

function Refresh-GdAllMonitorChoices {
    param($Context)
    $wasSuppress = $Context.Suppress
    $Context.Suppress = $true
    try {
        foreach ($definition in $script:GdRoleDefinitions) {
            $route = $Context.Model.Routing.Routes[$definition.Key]
            $ui = $Context.RouteUi[$definition.Key]
            Update-GdRouteMonitorChoices -Context $Context -Route $route -Ui $ui
        }
    } finally {
        $Context.Suppress = $wasSuppress
    }
}

# ---------------------------------------------------------------------------
# Route cards
# ---------------------------------------------------------------------------

function Add-GdCardRow {
    param($Table, $Control)
    $row = $Table.RowCount
    $Table.RowCount = $row + 1
    $Table.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $Control.Dock = [System.Windows.Forms.DockStyle]::Top
    $Table.Controls.Add($Control, 0, $row)
}

function New-GdRouteCard {
    param($Context, $Route, $Definition)
    $palette = $Context.Palette
    $card = New-Object System.Windows.Forms.GroupBox
    $card.Text = "  $($Definition.Label)"
    $card.Font = $Context.Fonts.Section
    $card.ForeColor = (Get-GdColor $Definition.Color)
    $card.BackColor = [System.Drawing.Color]::White
    $card.AutoSize = $false
    $card.Height = 300
    $card.Margin = New-Object System.Windows.Forms.Padding(0, 0, 12, 12)
    $card.Padding = New-Object System.Windows.Forms.Padding(12, 8, 12, 10)
    $card.Width = 540

    $inner = New-Object System.Windows.Forms.TableLayoutPanel
    $inner.ColumnCount = 1
    $inner.RowCount = 0
    $inner.AutoSize = $true
    $inner.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $inner.Dock = [System.Windows.Forms.DockStyle]::Top
    $inner.Width = 510
    $inner.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $card.Controls.Add($inner)

    $topRow = New-GdFlow
    $enabled = New-GdCheckBox -Text 'Enabled' -Font $Context.Fonts.Bold
    $enabled.ForeColor = $palette.Text
    $state = New-GdLabel -Text 'OFF' -Font $Context.Fonts.Bold -Color $palette.Muted
    $state.Margin = New-Object System.Windows.Forms.Padding(6, 5, 0, 3)
    $topRow.Controls.Add($enabled)
    $topRow.Controls.Add($state)
    Add-GdCardRow -Table $inner -Control $topRow

    # The main render resolution belongs to the main output card: it is a
    # source setting that applies in both monitor-management modes, while the
    # destination rectangles below scale the resulting image independently.
    $resolutionCombo = $null
    $refreshLabel = $null
    $refreshText = $null
    $animationLabel = $null
    $animationCombo = $null
    $noteSmoothing = $null
    if ($Route.Key -eq 'main') {
        $resolutionRow = New-GdFlow
        $resolutionLabel = New-GdLabel -Text 'Main render resolution' -Font $Context.Fonts.Bold -Color $palette.Text
        $resolutionLabel.Margin = New-Object System.Windows.Forms.Padding(0, 7, 10, 2)
        $resolutionCombo = New-GdComboBox -Width 300
        $resolutionCombo.Font = $Context.Fonts.Body
        $resolutionCombo.ForeColor = $palette.Text
        $resolutionCombo.AccessibleName = 'Main render resolution'
        $resolutionRow.Controls.Add($resolutionLabel)
        $resolutionRow.Controls.Add($resolutionCombo)
        Add-GdCardRow -Table $inner -Control $resolutionRow
        $Context.Controls.Resolution = $resolutionCombo

        # Game-wide rendering controls belong beside the main render
        # resolution: they describe the main canvas, not this route. They stay
        # editable in both monitor-management modes and while this output is
        # off.
        $refreshRow = New-GdFlow
        $refreshLabel = New-GdLabel -Text 'Refresh rate' -Font $Context.Fonts.Bold -Color $palette.Text
        $refreshLabel.Margin = New-Object System.Windows.Forms.Padding(0, 7, 10, 2)
        $refreshText = New-GdTextBox -Width 90
        $refreshText.Font = $Context.Fonts.Body
        $refreshText.ForeColor = $palette.Text
        $refreshText.AccessibleName = 'Refresh rate in hertz'
        $refreshHz = New-GdLabel -Text 'Hz' -Font $Context.Fonts.Body -Color $palette.Text
        $refreshHz.Margin = New-Object System.Windows.Forms.Padding(2, 7, 0, 2)
        $refreshRow.Controls.Add($refreshLabel)
        $refreshRow.Controls.Add($refreshText)
        $refreshRow.Controls.Add($refreshHz)
        Add-GdCardRow -Table $inner -Control $refreshRow

        $animationRow = New-GdFlow
        $animationLabel = New-GdLabel -Text 'Animation timing' -Font $Context.Fonts.Bold -Color $palette.Text
        $animationLabel.Margin = New-Object System.Windows.Forms.Padding(0, 7, 10, 2)
        $animationCombo = New-GdComboBox -Width 360
        $animationCombo.Font = $Context.Fonts.Body
        $animationCombo.ForeColor = $palette.Text
        $animationCombo.AccessibleName = 'Animation timing correction level'
        $animationRow.Controls.Add($animationLabel)
        $animationRow.Controls.Add($animationCombo)
        Add-GdCardRow -Table $inner -Control $animationRow

        $smoothingRow = New-GdFlow
        $noteSmoothing = New-GdCheckBox -Text 'Smooth note motion above 60 Hz' -Font $Context.Fonts.Body
        $noteSmoothing.ForeColor = $palette.Text
        $noteSmoothing.AccessibleName = 'Note smoothing'
        $noteSmoothing.Margin = New-Object System.Windows.Forms.Padding(0, 5, 12, 3)
        $smoothingRow.Controls.Add($noteSmoothing)
        Add-GdCardRow -Table $inner -Control $smoothingRow

        $Context.Controls.Refresh = $refreshText
        $Context.Controls.RefreshLabel = $refreshLabel
        $Context.Controls.AnimationTiming = $animationCombo
        $Context.Controls.AnimationLabel = $animationLabel
        $Context.Controls.NoteSmoothing = $noteSmoothing
    }

    # Side outputs draw the optional cabinet characters. This is deliberately a
    # per-output preference, not a copy of the game-wide [display] disables.
    $renderLive2D = $null
    if ($Route.HasRenderLive2D) {
        $renderRow = New-GdFlow
        $renderLive2D = New-GdCheckBox -Text 'Render Live2D characters' -Font $Context.Fonts.Body
        $renderLive2D.ForeColor = $palette.Text
        $renderLive2D.AccessibleName = "$($Definition.Label) render Live2D characters"
        $renderLive2D.Margin = New-Object System.Windows.Forms.Padding(0, 5, 12, 3)
        $renderRow.Controls.Add($renderLive2D)
        Add-GdCardRow -Table $inner -Control $renderRow
    }

    $monitorRow = New-GdFlow
    $monitorLabel = New-GdLabel -Text 'Monitor' -Font $Context.Fonts.Bold -Color $palette.Text
    $monitorLabel.Margin = New-Object System.Windows.Forms.Padding(0, 7, 10, 2)
    $monitorCombo = New-GdComboBox -Width 360
    $monitorCombo.Font = $Context.Fonts.Body
    $monitorCombo.ForeColor = $palette.Text
    $monitorCombo.AccessibleName = "$($Definition.Label) monitor"
    $monitorRow.Controls.Add($monitorLabel)
    $monitorRow.Controls.Add($monitorCombo)
    Add-GdCardRow -Table $inner -Control $monitorRow

    $placementRow = New-GdFlow
    $placementLabel = New-GdLabel -Text 'Placement' -Font $Context.Fonts.Bold -Color $palette.Text
    $placementLabel.Margin = New-Object System.Windows.Forms.Padding(0, 5, 10, 2)
    $fullRadio = New-GdRadioButton -Text 'Full monitor'
    $customRadio = New-GdRadioButton -Text 'Custom rectangle'
    $fullRadio.Font = $Context.Fonts.Body
    $customRadio.Font = $Context.Fonts.Body
    $fullRadio.ForeColor = $palette.Text
    $customRadio.ForeColor = $palette.Text
    $fullRadio.AccessibleName = "$($Definition.Label) uses full monitor"
    $customRadio.AccessibleName = "$($Definition.Label) uses custom rectangle"
    $placementRow.Controls.Add($placementLabel)
    $placementRow.Controls.Add($fullRadio)
    $placementRow.Controls.Add($customRadio)
    Add-GdCardRow -Table $inner -Control $placementRow

    $geometryRow = New-GdFlow
    $xText = New-GdTextBox -Width 120
    $yText = New-GdTextBox -Width 120
    $widthText = New-GdTextBox -Width 120
    $heightText = New-GdTextBox -Width 120
    foreach ($box in @($xText, $yText, $widthText, $heightText)) { $box.Font = $Context.Fonts.Body; $box.ForeColor = $palette.Text }
    $xText.AccessibleName = "$($Definition.Label) X offset"
    $yText.AccessibleName = "$($Definition.Label) Y offset"
    $widthText.AccessibleName = "$($Definition.Label) width"
    $heightText.AccessibleName = "$($Definition.Label) height"
    foreach ($pair in @(
        @{ Text = 'X'; Box = $xText },
        @{ Text = 'Y'; Box = $yText },
        @{ Text = 'Width'; Box = $widthText },
        @{ Text = 'Height'; Box = $heightText }
    )) {
        $lbl = New-GdLabel -Text $pair.Text -Font $Context.Fonts.Small -Color $palette.Muted
        $lbl.Margin = New-Object System.Windows.Forms.Padding(0, 7, 4, 2)
        $geometryRow.Controls.Add($lbl)
        $geometryRow.Controls.Add($pair.Box)
    }
    Add-GdCardRow -Table $inner -Control $geometryRow

    $fitRow = New-GdFlow
    $fitLabel = New-GdLabel -Text 'Scaling' -Font $Context.Fonts.Bold -Color $palette.Text
    $fitLabel.Margin = New-Object System.Windows.Forms.Padding(0, 7, 10, 2)
    $fitCombo = New-GdComboBox -Width 320
    $fitCombo.Font = $Context.Fonts.Body
    $fitCombo.ForeColor = $palette.Text
    $fitCombo.AccessibleName = "$($Definition.Label) scaling mode"
    $fitRow.Controls.Add($fitLabel)
    $fitRow.Controls.Add($fitCombo)
    $fitRow.MinimumSize = New-Object System.Drawing.Size(0, ($fitCombo.Height + 10))
    Add-GdCardRow -Table $inner -Control $fitRow

    $warning = New-GdLabel -Text '' -Font $Context.Fonts.Small -Color $palette.Warning
    $warning.AutoSize = $true
    $warning.MaximumSize = New-Object System.Drawing.Size(500, 0)
    $warning.Padding = New-Object System.Windows.Forms.Padding(8, 6, 8, 6)
    $warning.Margin = New-Object System.Windows.Forms.Padding(0, 6, 0, 2)
    $warning.Visible = $false
    Add-GdCardRow -Table $inner -Control $warning

    $ui = @{
        Card = $card
        EnabledCheck = $enabled
        StateLabel = $state
        MonitorCombo = $monitorCombo
        FullRadio = $fullRadio
        CustomRadio = $customRadio
        XText = $xText
        YText = $yText
        WidthText = $widthText
        HeightText = $heightText
        FitCombo = $fitCombo
        FitRow = $fitRow
        WarningLabel = $warning
        Inner = $inner
        HasResolution = ($Route.Key -eq 'main')
        ResolutionCombo = $resolutionCombo
        RefreshText = $refreshText
        AnimationCombo = $animationCombo
        NoteSmoothing = $noteSmoothing
        RenderLive2D = $renderLive2D
        Adjusting = $false
        LastCustomWidth = 0
        LastCustomHeight = 0
    }

    $routeKey = $Route.Key
    $enabled.Add_CheckedChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress) { return }
        $currentRoute = $Context.Model.Routing.Routes[$routeKey]
        Set-GdFieldFromUi -Field $currentRoute.Enabled -Text $(if ($sender.Checked) { '1' } else { '0' })
        Update-GdUi -Context $Context
    }.GetNewClosure())

    $monitorCombo.Add_SelectedIndexChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress -or $null -eq $sender.SelectedItem) { return }
        $currentRoute = $Context.Model.Routing.Routes[$routeKey]
        $item = $sender.SelectedItem
        if ([string]$item.Kind -eq 'empty') {
            Set-GdFieldFromUi -Field $currentRoute.Monitor -Text '' -EmptyMeansAbsent
        } else {
            Set-GdFieldFromUi -Field $currentRoute.Monitor -Text ([string]$item.Value)
        }
        Update-GdUi -Context $Context
    }.GetNewClosure())

    foreach ($pair in @(
        @{ Name = 'X'; Box = $xText },
        @{ Name = 'Y'; Box = $yText },
        @{ Name = 'Width'; Box = $widthText },
        @{ Name = 'Height'; Box = $heightText }
    )) {
        $pair.Box.Add_TextChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress) { return }
            $currentRoute = $Context.Model.Routing.Routes[$routeKey]
            Set-GdFieldFromUi -Field $currentRoute.$($pair.Name) -Text $sender.Text
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    $fullRadio.Add_CheckedChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress -or -not $sender.Checked) { return }
        $currentRoute = $Context.Model.Routing.Routes[$routeKey]
        if ($currentRoute.Width.Value -ne 0) { $Ui.LastCustomWidth = [int64]$currentRoute.Width.Value }
        if ($currentRoute.Height.Value -ne 0) { $Ui.LastCustomHeight = [int64]$currentRoute.Height.Value }
        $Context.Suppress = $true
        try {
            $Ui.WidthText.Text = '0'
            $Ui.HeightText.Text = '0'
        } finally {
            $Context.Suppress = $false
        }
        Set-GdFieldFromUi -Field $currentRoute.Width -Text '0'
        Set-GdFieldFromUi -Field $currentRoute.Height -Text '0'
        Update-GdUi -Context $Context
    }.GetNewClosure())

    $customRadio.Add_CheckedChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress -or -not $sender.Checked) { return }
        $currentRoute = $Context.Model.Routing.Routes[$routeKey]
        if ($currentRoute.Width.Value -eq 0 -and $currentRoute.Height.Value -eq 0) {
            $monitor = $null
            if ($null -ne $Ui.MonitorCombo.SelectedItem) { $monitor = $Ui.MonitorCombo.SelectedItem.Tag }
            if ($null -eq $monitor) { $monitor = Gd-GetPrimaryMonitor $Context.Monitors }
            $baseWidth = 960
            $baseHeight = [int][System.Math]::Round(960.0 * $currentRoute.SourceHeight / $currentRoute.SourceWidth)
            if ($null -ne $monitor) {
                $baseWidth = [System.Math]::Min(960, [int]$monitor.Width)
                $baseHeight = [int][System.Math]::Round($baseWidth * $currentRoute.SourceHeight / $currentRoute.SourceWidth)
                if ($baseHeight -gt $monitor.Height) {
                    $baseHeight = [int]$monitor.Height
                    $baseWidth = [int][System.Math]::Round($baseHeight * $currentRoute.SourceWidth / $currentRoute.SourceHeight)
                }
            }
            if ($Ui.LastCustomWidth -gt 0 -and $Ui.LastCustomHeight -gt 0) {
                $baseWidth = $Ui.LastCustomWidth
                $baseHeight = $Ui.LastCustomHeight
            }
            if ($baseWidth -lt 1) { $baseWidth = 1 }
            if ($baseHeight -lt 1) { $baseHeight = 1 }
            $Context.Suppress = $true
            try {
                $Ui.WidthText.Text = [string]$baseWidth
                $Ui.HeightText.Text = [string]$baseHeight
            } finally {
                $Context.Suppress = $false
            }
            Set-GdFieldFromUi -Field $currentRoute.Width -Text ([string]$baseWidth)
            Set-GdFieldFromUi -Field $currentRoute.Height -Text ([string]$baseHeight)
        }
        Update-GdUi -Context $Context
    }.GetNewClosure())

    $fitCombo.Add_SelectedIndexChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress -or $null -eq $sender.SelectedItem) { return }
        $currentRoute = $Context.Model.Routing.Routes[$routeKey]
        Set-GdFieldFromUi -Field $currentRoute.Fit -Text ([string]$sender.SelectedItem.Value)
        Update-GdUi -Context $Context
    }.GetNewClosure())

    if ($null -ne $resolutionCombo) {
        $resolutionCombo.Add_SelectedIndexChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress -or $null -eq $sender.SelectedItem) { return }
            $item = $sender.SelectedItem
            if ([string]$item.Kind -eq 'invalid') { return }
            $parts = ([string]$item.Value).Split('x')
            if ($parts.Count -ne 2) { return }
            Set-GdFieldFromUi -Field $Context.Model.Display.Width -Text $parts[0]
            Set-GdFieldFromUi -Field $Context.Model.Display.Height -Text $parts[1]
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    if ($null -ne $refreshText) {
        # Resolve Display on the current model: Reload replaces it.
        $refreshText.Add_TextChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress) { return }
            Set-GdFieldFromUi -Field $Context.Model.Display.Refresh -Text $sender.Text
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    if ($null -ne $animationCombo) {
        $animationCombo.Add_SelectedIndexChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress -or $null -eq $sender.SelectedItem) { return }
            $item = $sender.SelectedItem
            if ([string]$item.Kind -eq 'invalid') { return }
            Set-GdFieldFromUi -Field $Context.Model.Display.AnimationTiming -Text ([string]$item.Value)
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    if ($null -ne $noteSmoothing) {
        $noteSmoothing.Add_CheckedChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress) { return }
            Set-GdFieldFromUi -Field $Context.Model.Display.NoteSmoothing -Text $(if ($sender.Checked) { '1' } else { '0' })
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    if ($null -ne $renderLive2D) {
        $renderLive2D.Add_CheckedChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress) { return }
            $currentRoute = $Context.Model.Routing.Routes[$routeKey]
            if ($null -eq $currentRoute.RenderLive2D) { return }
            Set-GdFieldFromUi -Field $currentRoute.RenderLive2D -Text $(if ($sender.Checked) { '1' } else { '0' })
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    $card.Add_Resize({
        param($sender, $eventArgs)
        Resize-GdRouteCard -Context $Context -Route $Context.Model.Routing.Routes[$routeKey] -Ui $Ui
    }.GetNewClosure())

    $Context.RouteUi[$Route.Key] = $ui
    Resize-GdRouteCard -Context $Context -Route $Route -Ui $ui
    return $card
}

function Get-GdDeepestBottom {
    param($Parent)
    $maximum = 0
    foreach ($child in $Parent.Controls) {
        $bottom = [int]$child.Bottom
        if ($child.Controls.Count -gt 0) {
            $nested = Get-GdDeepestBottom -Parent $child
            if ($nested -gt $bottom) { $bottom = $nested }
        }
        if ($bottom -gt $maximum) { $maximum = $bottom }
    }
    return $maximum
}

function Resize-GdRouteCard {
    param($Context, $Route, $Ui)
    if ($null -eq $Ui -or $null -eq $Ui.Card) { return }
    if ($Ui.Adjusting) { return }
    $Ui.Adjusting = $true
    try {
        $card = $Ui.Card
        # Fixed caps are logical pixels; a 200% host reports DeviceDpi 192 and
        # must get proportionally wider controls instead of clipped text.
        $uiScale = 1.0
        if ($null -ne $Context.Form) {
            try {
                $uiScale = [double]$Context.Form.DeviceDpi / 96.0
                if ($uiScale -lt 1.0) { $uiScale = 1.0 }
            } catch { $uiScale = 1.0 }
        }
        $available = [System.Math]::Max(220, $card.ClientSize.Width - 28)
        $Ui.Inner.Width = $available
        $Ui.MonitorCombo.Width = [System.Math]::Max([int](180 * $uiScale), [System.Math]::Min([int](430 * $uiScale), $available - [int](78 * $uiScale)))
        # The scaling choice must show its own label even when the host font is
        # much larger than the design size. Wrapping the row is allowed, so the
        # combo may take the full card width instead of being clipped.
        $fitNeed = (Get-GdComboMaxLabelWidth -Combo $Ui.FitCombo) + [int](40 * $uiScale)
        $Ui.FitCombo.Width = [System.Math]::Max([int](150 * $uiScale), [System.Math]::Min($available, [System.Math]::Max($fitNeed, [int](170 * $uiScale))))
        $Ui.FitRow.MinimumSize = New-Object System.Drawing.Size(0, ($Ui.FitCombo.Height + 10))
        $Ui.WarningLabel.MaximumSize = New-Object System.Drawing.Size($available, 0)
        if ($null -ne $Ui.ResolutionCombo) {
            # The closed combo must show the full "Game default" label. Its
            # rendered text can be much wider than the design width in this
            # process's font/DPI context, so measure the items and let the
            # control grow inside the card instead of clipping the caption.
            $resolutionNeed = (Get-GdComboMaxLabelWidth -Combo $Ui.ResolutionCombo) + [int](52 * $uiScale)
            $Ui.ResolutionCombo.Width = [System.Math]::Max([int](200 * $uiScale), [System.Math]::Min($available, [System.Math]::Max($resolutionNeed, [int](320 * $uiScale))))
        }
        if ($null -ne $Ui.AnimationCombo) {
            # Same rule as the resolution combo: the closed list must show its
            # longest option, but never grow past the card body.
            $animationNeed = (Get-GdComboMaxLabelWidth -Combo $Ui.AnimationCombo) + [int](56 * $uiScale)
            $animationCap = [System.Math]::Max([int](160 * $uiScale), $available - [int](16 * $uiScale))
            $Ui.AnimationCombo.Width = [System.Math]::Max([int](200 * $uiScale), [System.Math]::Min($animationCap, [System.Math]::Max($animationNeed, [int](300 * $uiScale))))
        }
        $Ui.Inner.PerformLayout()
        $deepest = Get-GdDeepestBottom -Parent $Ui.Inner
        $targetHeight = [System.Math]::Max(200, $Ui.Inner.Top + $deepest + $card.Padding.Bottom + 4)
        if ($card.Height -ne $targetHeight) { $card.Height = $targetHeight }
    } finally {
        $Ui.Adjusting = $false
    }
}

function New-GdOutputTab {
    param($Context)
    $palette = $Context.Palette
    $tab = New-Object System.Windows.Forms.TabPage
    $tab.Text = 'Output layout'
    $tab.BackColor = $palette.Background
    $tab.Padding = New-Object System.Windows.Forms.Padding(12)
    $tab.AutoScroll = $false

    $root = New-Object System.Windows.Forms.TableLayoutPanel
    $root.Dock = [System.Windows.Forms.DockStyle]::Fill
    $root.ColumnCount = 1
    $root.RowCount = 2
    $root.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $tab.Controls.Add($root)

    $routingPanel = New-Object System.Windows.Forms.Panel
    # The panel's height comes from its visible content (Update-GdHeaderSize).
    # A TopDown FlowLayoutPanel drops invisible children entirely, so the
    # Game windows group leaves no blank band in Custom layout; a
    # TableLayoutPanel would keep the collapsed row's space.
    $routingPanel.AutoSize = $false
    $routingPanel.Dock = [System.Windows.Forms.DockStyle]::Top
    $routingPanel.BackColor = [System.Drawing.Color]::White
    $routingPanel.Padding = New-Object System.Windows.Forms.Padding(10, 8, 10, 8)
    $routingPanel.Margin = New-Object System.Windows.Forms.Padding(0, 0, 0, 8)
    $routingLayout = New-GdFlow -Direction TopDown -Wrap $false
    $routingLayout.Dock = [System.Windows.Forms.DockStyle]::Top
    $routingLayout.Margin = New-Object System.Windows.Forms.Padding(0)
    $routingPanel.Controls.Add($routingLayout)

    # Monitor management mode is the single mode control: Custom layout maps to
    # [outputs] Enabled=1, Game controlled maps to 0. The saved value 1:1.
    $topFlow = New-GdFlow
    $modeLabel = New-GdLabel -Text 'Monitor management mode' -Font $Context.Fonts.Bold -Color $palette.Text
    $modeLabel.Margin = New-Object System.Windows.Forms.Padding(0, 6, 8, 2)
    $modeCombo = New-GdComboBox -Width 210
    $modeCombo.AccessibleName = 'Monitor management mode'
    $missingLabel = New-GdLabel -Text 'Missing monitor:' -Font $Context.Fonts.Small -Color $palette.Muted
    $missingLabel.Margin = New-Object System.Windows.Forms.Padding(18, 6, 6, 2)
    $missingCombo = New-GdComboBox -Width 240
    $missingCombo.AccessibleName = 'Missing monitor policy'
    $refreshButton = New-GdButton -Text 'Refresh'
    $identifyButton = New-GdButton -Text 'Identify'
    $refreshButton.AccessibleName = 'Refresh the monitor list'
    $identifyButton.AccessibleName = 'Show temporary labels on each physical monitor'
    $topFlow.Controls.Add($modeLabel)
    $topFlow.Controls.Add($modeCombo)
    $topFlow.Controls.Add($missingLabel)
    $topFlow.Controls.Add($missingCombo)
    $topFlow.Controls.Add($refreshButton)
    $topFlow.Controls.Add($identifyButton)
    $topFlow.Margin = New-Object System.Windows.Forms.Padding(0, 0, 0, 2)
    $routingLayout.Controls.Add($topFlow)

    $notice = New-GdLabel -Text '' -Font $Context.Fonts.Small -Color $palette.Info
    $notice.AutoSize = $true
    $notice.MaximumSize = New-Object System.Drawing.Size(980, 0)
    $notice.Padding = New-Object System.Windows.Forms.Padding(8, 6, 8, 6)
    $notice.Margin = New-Object System.Windows.Forms.Padding(0, 4, 0, 0)
    $notice.Visible = $false
    $routingLayout.Controls.Add($notice)

    # The [display] disables apply to the game's own windows. They are shown
    # here, separate from the output cards, and only in Game controlled mode
    # because Custom layout ignores them. The whole group is hidden in custom
    # layout so the main card stays near the top.
    $legacyGroup = New-GdGroupBox -Text 'Game windows' -Font $Context.Fonts.Bold -Color $palette.Text
    $legacyGroup.Margin = New-Object System.Windows.Forms.Padding(0, 6, 0, 0)
    $legacyFlow = New-GdFlow -Direction TopDown -Wrap $false
    $legacyFlow.Dock = [System.Windows.Forms.DockStyle]::None
    $legacyFlow.Anchor = [System.Windows.Forms.AnchorStyles]::Top -bor [System.Windows.Forms.AnchorStyles]::Left -bor [System.Windows.Forms.AnchorStyles]::Right
    $legacyFlow.Location = New-Object System.Drawing.Point($legacyGroup.Padding.Left, $legacyGroup.Padding.Top)
    $disableLive2D = New-GdCheckBox -Text 'Disable optional left/right Live2D cabinet characters' -Font $Context.Fonts.Body
    $disableLive2D.AccessibleName = 'Disable optional side characters in game controlled mode'
    $disableSide = New-GdCheckBox -Text 'Disable side video/effect compositing and side characters' -Font $Context.Fonts.Body
    $disableSide.AccessibleName = 'Disable side compositing in game controlled mode'
    $legacyFlow.Controls.Add($disableLive2D)
    $legacyFlow.Controls.Add($disableSide)
    $legacyGroup.Controls.Add($legacyFlow)
    $legacyGroup.Add_Resize({
        param($sender, $eventArgs)
        $sender.Controls[0].Width = [System.Math]::Max(200, $sender.ClientSize.Width - $sender.Padding.Horizontal)
    }.GetNewClosure())
    $routingLayout.Controls.Add($legacyGroup)
    $Context.Controls.DisableLive2D = $disableLive2D
    $Context.Controls.DisableSideCompositing = $disableSide
    $Context.Controls.LegacyGroup = $legacyGroup

    $root.Controls.Add($routingPanel, 0, 0)

    $content = New-Object System.Windows.Forms.TableLayoutPanel
    $content.Dock = [System.Windows.Forms.DockStyle]::Fill
    $content.ColumnCount = 1
    $content.RowCount = 1
    $content.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $content.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $content.Margin = New-Object System.Windows.Forms.Padding(0)
    $root.Controls.Add($content, 0, 1)

    $cardsHost = New-Object System.Windows.Forms.FlowLayoutPanel
    $cardsHost.Dock = [System.Windows.Forms.DockStyle]::Fill
    $cardsHost.AutoScroll = $true
    $cardsHost.WrapContents = $true
    $cardsHost.FlowDirection = [System.Windows.Forms.FlowDirection]::LeftToRight
    $cardsHost.BackColor = $palette.Background
    $cardsHost.Padding = New-Object System.Windows.Forms.Padding(0, 2, 6, 8)
    $cardsHost.Margin = New-Object System.Windows.Forms.Padding(0)
    $content.Controls.Add($cardsHost, 0, 0)
    $Context.Controls.ContentLayout = $content

    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $Context.Model.Routing.Routes[$definition.Key]
        $card = New-GdRouteCard -Context $Context -Route $route -Definition $definition
        $cardsHost.Controls.Add($card)
    }

    $Context.Controls.ModeCombo = $modeCombo
    $Context.Controls.MissingPolicy = $missingCombo
    $Context.Controls.NoticeLabel = $notice
    $Context.Controls.CardsHost = $cardsHost
    $Context.Controls.OutputTab = $tab
    $Context.Controls.OutputRoot = $root
    $Context.Controls.RoutingPanel = $routingPanel
    $Context.Controls.RoutingLayout = $routingLayout

    $modeCombo.Add_SelectedIndexChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress -or $null -eq $sender.SelectedItem) { return }
        $item = $sender.SelectedItem
        # The invalid saved entry is inert; only a real mode choice mutates the
        # model. Values, monitors and geometry are never reset here.
        if ([string]$item.Kind -eq 'invalid') { return }
        Set-GdFieldFromUi -Field $Context.Model.Routing.Enabled -Text ([string]$item.Value)
        Refresh-GdAllMonitorChoices -Context $Context
        Update-GdUi -Context $Context
    }.GetNewClosure())

    foreach ($pair in @(
        @{ Control = $disableLive2D; Key = 'DisableLive2D' },
        @{ Control = $disableSide; Key = 'DisableSideCompositing' }
    )) {
        $fieldKey = [string]$pair.Key
        $pair.Control.Add_CheckedChanged({
            param($sender, $eventArgs)
            if ($Context.Suppress) { return }
            # Resolve the field on the current model: Reload replaces it.
            Set-GdFieldFromUi -Field $Context.Model.Display.$fieldKey -Text $(if ($sender.Checked) { '1' } else { '0' })
            Update-GdUi -Context $Context
        }.GetNewClosure())
    }

    $missingCombo.Add_SelectedIndexChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress -or $null -eq $sender.SelectedItem) { return }
        $item = $sender.SelectedItem
        if ([string]$item.Kind -eq 'invalid') { return }
        Set-GdFieldFromUi -Field $Context.Model.Routing.MissingMonitor -Text ([string]$item.Value)
        Refresh-GdAllMonitorChoices -Context $Context
        Update-GdUi -Context $Context
    }.GetNewClosure())

    $refreshButton.Add_Click({
        param($sender, $eventArgs)
        try {
            $Context.Monitors = @(Get-GdMonitors)
            Refresh-GdAllMonitorChoices -Context $Context
            Update-GdUi -Context $Context
            $Context.Controls.StatusState.Text = "Monitors refreshed: $(@($Context.Monitors).Count)"
        } catch {
            Show-GdMessage -Context $Context -Text ("Could not enumerate monitors:`r`n" + $_.Exception.Message) -Title 'Monitor refresh failed' -Icon Warning
        }
    }.GetNewClosure())

    $identifyButton.Add_Click({
        param($sender, $eventArgs)
        Show-GdIdentifyOverlays -Context $Context
    }.GetNewClosure())

    $cardsHost.Add_Resize({
        param($sender, $eventArgs)
        if (-not $Context.Suppress) { Update-GdCardWidths -Context $Context }
    }.GetNewClosure())

    $root.Add_Resize({
        param($sender, $eventArgs)
        $width = [System.Math]::Max(300, $root.ClientSize.Width - 30)
        $notice.MaximumSize = New-Object System.Drawing.Size($width, 0)
        Update-GdHeaderSize -Context $Context
        if (-not $Context.Suppress) { Update-GdCardWidths -Context $Context }
    }.GetNewClosure())

    $tab.Add_Resize({
        param($sender, $eventArgs)
        if (-not $Context.Suppress) { Update-GdOutputWidths -Context $Context }
    }.GetNewClosure())

    return $tab
}

function Update-GdOutputWidths {
    param($Context)
    Update-GdOutputLayout -Context $Context
}

function Update-GdOutputLayout {
    param($Context)
    $form = $Context.Form
    $tab = $Context.Controls.OutputTab
    $root = $Context.Controls.OutputRoot
    $content = $Context.Controls.ContentLayout
    $cards = $Context.Controls.CardsHost
    if ($null -eq $form -or $null -eq $tab -or $null -eq $root -or $null -eq $content -or $null -eq $cards) { return }
    if ($Context.LayoutUpdating) { return }
    $Context.LayoutUpdating = $true
    $tab.SuspendLayout()
    $root.SuspendLayout()
    $content.SuspendLayout()
    $cards.SuspendLayout()
    try {
        $wideTall = ($form.ClientSize.Width -ge 1400) -and ($form.ClientSize.Height -ge 820)
        $Context.SingleColumn = -not $wideTall
        $root.RowStyles.Clear()
        $content.ColumnStyles.Clear()
        $content.RowStyles.Clear()
        $content.Controls.Clear()
        $content.ColumnCount = 1
        $content.RowCount = 1
        $content.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
        $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
        if ($wideTall) {
            # Wide and tall: the card column fills the page and scrolls on its
            # own. There is no second column to reserve.
            $tab.AutoScroll = $false
            $root.Dock = [System.Windows.Forms.DockStyle]::Fill
            $root.AutoSize = $false
            $root.MinimumSize = New-Object System.Drawing.Size(0, 0)
            $root.MaximumSize = New-Object System.Drawing.Size(0, 0)
            $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
            $content.Dock = [System.Windows.Forms.DockStyle]::Fill
            $content.AutoSize = $false
            $content.MinimumSize = New-Object System.Drawing.Size(0, 0)
            $content.MaximumSize = New-Object System.Drawing.Size(0, 0)
            $content.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
            $cards.Dock = [System.Windows.Forms.DockStyle]::Fill
            $cards.AutoSize = $false
            $cards.AutoScroll = $true
            $cards.MinimumSize = New-Object System.Drawing.Size(0, 0)
            $cards.MaximumSize = New-Object System.Drawing.Size(0, 0)
        } else {
            # Small window: one wrapping card column that grows inside the
            # scrolling page, so the fixed Save bar never moves.
            $tab.AutoScroll = $true
            $width = [System.Math]::Max(420, $tab.ClientSize.Width - 28)
            $root.Dock = [System.Windows.Forms.DockStyle]::Top
            $root.AutoSize = $true
            $root.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
            $root.MinimumSize = New-Object System.Drawing.Size($width, 0)
            $root.MaximumSize = New-Object System.Drawing.Size($width, 0)
            $root.Width = $width
            $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
            $content.Dock = [System.Windows.Forms.DockStyle]::Top
            $content.AutoSize = $true
            $content.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
            $content.MinimumSize = New-Object System.Drawing.Size($width, 0)
            $content.MaximumSize = New-Object System.Drawing.Size($width, 0)
            $content.Width = $width
            $content.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
            $cards.Dock = [System.Windows.Forms.DockStyle]::Top
            $cards.AutoSize = $true
            $cards.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
            $cards.AutoScroll = $false
            $cards.MinimumSize = New-Object System.Drawing.Size([System.Math]::Max(320, $width - 8), 0)
            $cards.MaximumSize = New-Object System.Drawing.Size([System.Math]::Max(320, $width - 8), 0)
            $cards.Width = [System.Math]::Max(320, $width - 8)
        }
        $content.Controls.Add($cards, 0, 0)
        $cards.PerformLayout()
        $content.PerformLayout()
        $root.PerformLayout()
        Update-GdCardWidths -Context $Context
    } finally {
        $cards.ResumeLayout($true)
        $content.ResumeLayout($true)
        $root.ResumeLayout($true)
        $tab.ResumeLayout($true)
        $Context.LayoutUpdating = $false
    }
    $modeCombo = $Context.Controls.ModeCombo
    if ($null -ne $modeCombo) {
        # Keep the closed mode caption readable when the host font is larger
        # than the design size; the header row may wrap instead of clipping.
        $need = (Get-GdComboMaxLabelWidth -Combo $modeCombo) + 40
        $panel = $Context.Controls.RoutingPanel
        $limit = [System.Math]::Max(220, $(if ($null -ne $panel) { $panel.ClientSize.Width - 48 } else { 900 }))
        $modeCombo.Width = [System.Math]::Max(190, [System.Math]::Min($limit, $need))
    }
    Update-GdHeaderSize -Context $Context
}

function Update-GdCardWidths {
    param($Context)
    $hostPanel = $Context.Controls.CardsHost
    if ($null -eq $hostPanel) { return }
    $available = [System.Math]::Max(280, $hostPanel.ClientSize.Width - 24)
    $scale = 1.0
    if ($null -ne $Context.Form) {
        try { $scale = [double]$Context.Form.DeviceDpi / 96.0 } catch { $scale = 1.0 }
    }
    $gap = 12
    $minTwoColumn = [int](500 * $scale)
    if ($Context.SingleColumn -or $available -lt (2 * $minTwoColumn + $gap)) {
        $width = [int]$available
    } else {
        $width = [int][System.Math]::Floor(($available - $gap) / 2)
    }
    foreach ($definition in $script:GdRoleDefinitions) {
        $ui = $Context.RouteUi[$definition.Key]
        if ($null -ne $ui.Card) {
            $ui.Card.Width = [System.Math]::Max(280, $width)
            Resize-GdRouteCard -Context $Context -Route $Context.Model.Routing.Routes[$definition.Key] -Ui $ui
        }
    }
}

function New-GdRenderingTab {
    param($Context)
    $palette = $Context.Palette
    $tab = New-Object System.Windows.Forms.TabPage
    $tab.Text = 'Other settings'
    $tab.BackColor = $palette.Background
    $tab.Padding = New-Object System.Windows.Forms.Padding(12)
    $tab.AutoScroll = $true

    $outer = New-Object System.Windows.Forms.TableLayoutPanel
    $outer.Dock = [System.Windows.Forms.DockStyle]::Top
    $outer.AutoSize = $true
    $outer.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $outer.ColumnCount = 1
    $outer.RowCount = 0
    $outer.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $tab.Controls.Add($outer)

    function Add-RenderingGroup {
        param($Group)
        $row = $outer.RowCount
        $outer.RowCount = $row + 1
        $outer.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
        $Group.Dock = [System.Windows.Forms.DockStyle]::Top
        if ($Group.Controls.Count -gt 0) {
            $inner = $Group.Controls[0]
            $inner.Dock = [System.Windows.Forms.DockStyle]::None
            $inner.Anchor = [System.Windows.Forms.AnchorStyles]::Top -bor [System.Windows.Forms.AnchorStyles]::Left -bor [System.Windows.Forms.AnchorStyles]::Right
            $inner.Location = New-Object System.Drawing.Point($Group.Padding.Left, $Group.Padding.Top)
            $Group.Add_Resize({
                param($sender, $eventArgs)
                if ($sender.Controls.Count -gt 0) {
                    $sender.Controls[0].Width = [System.Math]::Max(200, $sender.ClientSize.Width - $sender.Padding.Horizontal)
                }
            }.GetNewClosure())
        }
        $outer.Controls.Add($Group, 0, $row)
    }

    $defaultsGroup = New-GdGroupBox -Text 'Game rendering defaults' -Font $Context.Fonts.Bold -Color $palette.Text
    $defaultsFlow = New-GdFlow -Direction TopDown -Wrap $false
    $defaultsRow = New-GdFlow
    $restoreButton = New-GdButton -Text 'Restore game rendering defaults'
    $restoreButton.AccessibleName = 'Restore the game rendering defaults'
    $defaultsRow.Controls.Add($restoreButton)
    $defaultsFlow.Controls.Add($defaultsRow)
    $defaultsGroup.Controls.Add($defaultsFlow)
    Add-RenderingGroup -Group $defaultsGroup

    $diagnosticsGroup = New-GdGroupBox -Text 'Diagnostics' -Font $Context.Fonts.Bold -Color $palette.Text
    $diagnosticsFlow = New-GdFlow -Direction TopDown -Wrap $false
    $diagnostics = New-GdCheckBox -Text 'Extra note/selection logging and Ctrl+Shift+F8 screenshots' -Font $Context.Fonts.Body
    $diagnostics.AccessibleName = 'Diagnostics'
    $diagnosticsFlow.Controls.Add($diagnostics)
    $diagnosticsGroup.Controls.Add($diagnosticsFlow)
    Add-RenderingGroup -Group $diagnosticsGroup

    $Context.Controls.Diagnostics = $diagnostics
    $Context.Controls.RestoreRenderingDefaults = $restoreButton
    $Context.Controls.RenderingOuter = $outer
    $Context.Controls.TimingTab = $tab
    $Context.Controls.OtherTab = $tab

    $restoreButton.Add_Click({
        param($sender, $eventArgs)
        $changed = Set-GdGameRenderingDefaults -Model $Context.Model
        # Validate before repopulating: the controls are filled from the model's
        # parsed Value/Valid fields, and stale invalid state would otherwise
        # keep showing an "invalid saved value" entry after the restore. This
        # recomputes every field, so routing errors and unknown values survive
        # unchanged.
        $null = Update-GdModel -Model $Context.Model -Monitors $Context.Monitors
        $wasSuppress = $Context.Suppress
        $Context.Suppress = $true
        try {
            Populate-GdControls -Context $Context
        } finally {
            $Context.Suppress = $wasSuppress
        }
        Update-GdUi -Context $Context
        if ($changed) {
            $Context.Controls.StatusState.Text = 'Game rendering defaults restored in the editor; Save to write them.'
            $Context.Controls.StatusState.ForeColor = $Context.Palette.Warning
        } else {
            $Context.Controls.StatusState.Text = 'Already using the game rendering defaults.'
            $Context.Controls.StatusState.ForeColor = $Context.Palette.Muted
        }
    }.GetNewClosure())

    $diagnostics.Add_CheckedChanged({
        param($sender, $eventArgs)
        if ($Context.Suppress) { return }
        Set-GdFieldFromUi -Field $Context.Model.Display.Diagnostics -Text $(if ($sender.Checked) { '1' } else { '0' })
        Update-GdUi -Context $Context
    }.GetNewClosure())

    return $tab
}

# ---------------------------------------------------------------------------
# Dialogs and file actions
# ---------------------------------------------------------------------------

function Show-GdMessage {
    param($Context, [string]$Text, [string]$Title = 'GDMOD Arena Configuration', [string]$Icon = 'Information', [string]$Buttons = 'OK')
    if ($Context.NonInteractive) {
        $Context.Messages += [pscustomobject]@{ Title = $Title; Text = $Text; Icon = $Icon; Buttons = $Buttons }
        return 'OK'
    }
    $iconValue = switch ($Icon) {
        'Warning' { [System.Windows.Forms.MessageBoxIcon]::Warning }
        'Error' { [System.Windows.Forms.MessageBoxIcon]::Error }
        'Question' { [System.Windows.Forms.MessageBoxIcon]::Question }
        default { [System.Windows.Forms.MessageBoxIcon]::Information }
    }
    $buttonValue = switch ($Buttons) {
        'YesNoCancel' { [System.Windows.Forms.MessageBoxButtons]::YesNoCancel }
        'YesNo' { [System.Windows.Forms.MessageBoxButtons]::YesNo }
        'OKCancel' { [System.Windows.Forms.MessageBoxButtons]::OKCancel }
        default { [System.Windows.Forms.MessageBoxButtons]::OK }
    }
    $result = [System.Windows.Forms.MessageBox]::Show($Context.Form, $Text, $Title, $buttonValue, $iconValue)
    return $result.ToString()
}

function Confirm-GdDiscard {
    param($Context, [string]$Action = 'continue')
    if (-not (Test-GdModelDirty -Model $Context.Model -BaselineSnapshot $Context.BaselineSnapshot)) { return $true }
    if ($Context.NonInteractive) {
        $Context.Messages += [pscustomobject]@{ Title = 'Unsaved changes'; Text = "Non-interactive: discarding unsaved changes before $Action."; Icon = 'Warning'; Buttons = 'YesNoCancel' }
        return $true
    }
    $answer = [System.Windows.Forms.MessageBox]::Show($Context.Form,
        "There are unsaved changes in this INI.`r`n`r`nSave them before you $Action?",
        'Unsaved changes', [System.Windows.Forms.MessageBoxButtons]::YesNoCancel,
        [System.Windows.Forms.MessageBoxIcon]::Warning, [System.Windows.Forms.MessageBoxDefaultButton]::Button1)
    if ($answer -eq [System.Windows.Forms.DialogResult]::Cancel) { return $false }
    if ($answer -eq [System.Windows.Forms.DialogResult]::Yes) {
        return (Invoke-GdSave -Context $Context)
    }
    return $true
}

function Invoke-GdOpenPath {
    param($Context, [string]$Path)
    if ([string]::IsNullOrEmpty($Path)) { return $false }
    if (-not (Confirm-GdDiscard -Context $Context -Action 'open another file')) { return $false }
    try {
        $full = [System.IO.Path]::GetFullPath($Path)
        $model = Gd-ReadConfig -Path $full
    } catch {
        Show-GdMessage -Context $Context -Text ("Could not read the INI:`r`n" + $_.Exception.Message) -Title 'Open failed' -Icon Error
        return $false
    }
    if ($model.LoadErrors.Count -gt 0) {
        Show-GdMessage -Context $Context -Text ("The file was not loaded and the current target was not changed:`r`n`r`n" + ($model.LoadErrors -join "`r`n")) -Title 'Load failed' -Icon Error
        return $false
    }
    $Context.Model = $model
    $Context.Path = $full
    $Context.ExternalChanged = $false
    $Context.LoadFailed = $false
    $Context.LoadNotice = $(if ($model.Exists) { '' } else { 'New configuration. Save to create the file.' })
    $Context.BaselineSnapshot = $null
    $Context.Suppress = $true
    try {
        Populate-GdControls -Context $Context
        Refresh-GdAllMonitorChoices -Context $Context
    } finally {
        $Context.Suppress = $false
    }
    Update-GdUi -Context $Context
    $Context.BaselineSnapshot = Get-GdModelSnapshot -Model $Context.Model
    Update-GdDirtyState -Context $Context
    Update-GdExternalState -Context $Context
    if ($null -ne $Context.Controls.SaveButton) { $Context.Controls.SaveButton.Enabled = $true }
    return $true
}

function Invoke-GdOpen {
    param($Context)
    if (-not (Confirm-GdDiscard -Context $Context -Action 'open another file')) { return $false }
    $dialog = New-Object System.Windows.Forms.OpenFileDialog
    $dialog.Title = 'Open gd-arena-fix configuration'
    $dialog.Filter = 'INI files (*.ini)|*.ini|All files (*.*)|*.*'
    $dialog.CheckFileExists = $true
    $dialog.Multiselect = $false
    $currentDirectory = [System.IO.Path]::GetDirectoryName($Context.Path)
    if (-not [string]::IsNullOrEmpty($currentDirectory) -and (Test-Path -LiteralPath $currentDirectory -PathType Container)) {
        $dialog.InitialDirectory = $currentDirectory
    }
    if ($dialog.ShowDialog($Context.Form) -ne [System.Windows.Forms.DialogResult]::OK) { return $false }
    return (Invoke-GdOpenPath -Context $Context -Path $dialog.FileName)
}

function Invoke-GdReload {
    param($Context)
    if (-not (Confirm-GdDiscard -Context $Context -Action 'reload the file')) { return $false }
    return (Invoke-GdOpenPath -Context $Context -Path $Context.Path)
}

function Invoke-GdSaveAs {
    param($Context)
    $dialog = New-Object System.Windows.Forms.SaveFileDialog
    $dialog.Title = 'Save gd-arena-fix configuration as'
    $dialog.Filter = 'INI files (*.ini)|*.ini|All files (*.*)|*.*'
    $dialog.DefaultExt = 'ini'
    $dialog.AddExtension = $true
    $dialog.OverwritePrompt = $true
    $dialog.FileName = [System.IO.Path]::GetFileName($Context.Path)
    $directory = [System.IO.Path]::GetDirectoryName($Context.Path)
    if (-not [string]::IsNullOrEmpty($directory) -and (Test-Path -LiteralPath $directory -PathType Container)) {
        $dialog.InitialDirectory = $directory
    }
    if ($dialog.ShowDialog($Context.Form) -ne [System.Windows.Forms.DialogResult]::OK) { return $false }
    return (Invoke-GdSave -Context $Context -TargetPath $dialog.FileName)
}

function Scroll-GdControlIntoView {
    param($Control)
    # Validation focus can target a control that is scrolled out of view: the
    # Output layout page scrolls in the small layout and the card column
    # scrolls in the wide layout. Bring the control back into view explicitly;
    # Focus() alone does not reliably scroll a nested child in WinForms.
    if ($null -eq $Control) { return }
    $parent = $Control.Parent
    while ($null -ne $parent) {
        if ($parent -is [System.Windows.Forms.ScrollableControl] -and $parent.AutoScroll) {
            try {
                $origin = $parent.PointToClient($Control.PointToScreen((New-Object System.Drawing.Point(0, 0))))
                $currentX = -[int]$parent.AutoScrollPosition.X
                $currentY = -[int]$parent.AutoScrollPosition.Y
                $newX = $currentX
                $newY = $currentY
                if ($origin.X -lt 0) {
                    $newX = [System.Math]::Max(0, $currentX + $origin.X - 8)
                } elseif (($origin.X + $Control.Width) -gt $parent.ClientSize.Width) {
                    $newX = $currentX + $origin.X + $Control.Width - $parent.ClientSize.Width + 8
                }
                if ($origin.Y -lt 0) {
                    $newY = [System.Math]::Max(0, $currentY + $origin.Y - 8)
                } elseif (($origin.Y + $Control.Height) -gt $parent.ClientSize.Height) {
                    $newY = $currentY + $origin.Y + $Control.Height - $parent.ClientSize.Height + 8
                }
                if ($newX -ne $currentX -or $newY -ne $currentY) {
                    $parent.AutoScrollPosition = New-Object System.Drawing.Point($newX, $newY)
                }
            } catch { }
        }
        $parent = $parent.Parent
    }
}

function Focus-GdControl {
    param($Context, $Control)
    if ($null -eq $Control) { return $false }
    # Validation icons may point at a control on another tab. Select the tab
    # that owns it first, otherwise WinForms cannot focus it.
    $parent = $Control.Parent
    while ($null -ne $parent) {
        if ($parent -is [System.Windows.Forms.TabPage]) {
            if ($null -ne $Context.Controls.Tabs -and $Context.Controls.Tabs.SelectedTab -ne $parent) {
                $Context.Controls.Tabs.SelectedTab = $parent
                [System.Windows.Forms.Application]::DoEvents()
            }
            break
        }
        $parent = $parent.Parent
    }
    Scroll-GdControlIntoView -Control $Control
    [System.Windows.Forms.Application]::DoEvents()
    if ($Control.CanFocus) {
        $Control.Focus()
        return $true
    }
    return $false
}

function Invoke-GdSave {
    param($Context, [string]$TargetPath = '', [switch]$ExplicitOverwrite)
    $target = $(if ([string]::IsNullOrEmpty($TargetPath)) { $Context.Path } else { [System.IO.Path]::GetFullPath($TargetPath) })
    if ([string]::IsNullOrEmpty($target)) {
        return (Invoke-GdSaveAs -Context $Context)
    }
    $Context.Suppress = $false
    $null = Update-GdModel -Model $Context.Model -Monitors $Context.Monitors
    if ($Context.Model.Validation.Errors.Count -gt 0) {
        $messages = @($Context.Model.Validation.Errors | ForEach-Object { $_.Message })
        Show-GdMessage -Context $Context -Text ("The configuration was not written. Fix these problems first:`r`n`r`n- " + ($messages -join "`r`n- ")) -Title 'Validation errors' -Icon Error
        foreach ($entry in $Context.Model.Validation.Errors) {
            if ($Context.ControlMap.ContainsKey($entry.ControlKey)) {
                $control = $Context.ControlMap[$entry.ControlKey]
                if (Focus-GdControl -Context $Context -Control $control) { break }
            }
        }
        return $false
    }

    $samePath = ($target -ieq $Context.Path)
    $expected = $null
    if ($samePath) {
        $expected = $Context.Model.Fingerprint
    } else {
        $expected = Get-GdFileFingerprint -Path $target
    }
    if ($samePath -and -not $ExplicitOverwrite -and (Test-GdFileChanged -Fingerprint $Context.Model.Fingerprint -Path $target)) {
        if ($Context.NonInteractive) {
            $Context.Messages += [pscustomobject]@{ Title = 'File changed'; Text = 'External edit detected; save was not performed.'; Icon = 'Warning'; Buttons = 'YesNoCancel' }
            return $false
        }
        $answer = [System.Windows.Forms.MessageBox]::Show($Context.Form,
            "The INI changed on disk since it was loaded. Reloading is recommended so those changes are not overwritten.`r`n`r`nYes = reload and discard editor changes`r`nNo = save anyway (a backup is made)`r`nCancel = do nothing",
            'File changed on disk', [System.Windows.Forms.MessageBoxButtons]::YesNoCancel,
            [System.Windows.Forms.MessageBoxIcon]::Warning, [System.Windows.Forms.MessageBoxDefaultButton]::Button1)
        if ($answer -eq [System.Windows.Forms.DialogResult]::Cancel) { return $false }
        if ($answer -eq [System.Windows.Forms.DialogResult]::Yes) {
            $null = Invoke-GdReload -Context $Context
            return $false
        }
        $ExplicitOverwrite = $true
        $expected = $null
    }

    $needBackup = (-not $Context.BackedUpPaths.ContainsKey($target)) -or $ExplicitOverwrite
    try {
        $result = Save-GdConfig -Model $Context.Model -Path $target -CreateBackup ([bool]$needBackup) -ExpectedFingerprint $expected
    } catch {
        if ($_.Exception.Data.Contains('GdConflict')) {
            Show-GdMessage -Context $Context -Text ($_.Exception.Message + "`r`n`r`nReload the file before saving.") -Title 'File changed on disk' -Icon Warning
        } else {
            Show-GdMessage -Context $Context -Text ("The INI was not written. The original target is unchanged.`r`n`r`n" + $_.Exception.Message) -Title 'Save failed' -Icon Error
        }
        return $false
    }

    try {
        $reloaded = Gd-ReadConfig -Path $target
        if ($reloaded.LoadErrors.Count -gt 0) {
            Show-GdMessage -Context $Context -Text ("The file was written, but re-reading it reported:`r`n" + ($reloaded.LoadErrors -join "`r`n")) -Title 'Saved with warnings' -Icon Warning
        }
        $Context.Model = $reloaded
        $Context.Path = $target
        $Context.ExternalChanged = $false
        $Context.LoadFailed = $false
        $Context.LoadNotice = $(if ($null -ne $result.BackupPath) { "Saved. Previous file backed up as " + [System.IO.Path]::GetFileName($result.BackupPath) } else { '' })
        $Context.BackedUpPaths[$target] = $true
        $Context.BaselineSnapshot = $null
        $Context.Suppress = $true
        try {
            Populate-GdControls -Context $Context
            Refresh-GdAllMonitorChoices -Context $Context
        } finally {
            $Context.Suppress = $false
        }
        Update-GdUi -Context $Context
        $Context.BaselineSnapshot = Get-GdModelSnapshot -Model $Context.Model
        Update-GdDirtyState -Context $Context
        Update-GdBanner -Context $Context
        $Context.Controls.StatusState.Text = 'Saved ' + (Get-Date).ToString('HH:mm:ss')
        $Context.Controls.StatusState.ForeColor = $Context.Palette.Success
    } catch {
        Show-GdMessage -Context $Context -Text ("The file was written, but the editor could not refresh its view:`r`n" + $_.Exception.Message) -Title 'Saved' -Icon Warning
    }
    return $true
}

# ---------------------------------------------------------------------------
# Identify overlays and screenshots
# ---------------------------------------------------------------------------

function Close-GdIdentifyOverlays {
    param($Context)
    foreach ($overlay in @($Context.IdentifyOverlays)) {
        try {
            if ($null -ne $overlay.Tag) {
                $timer = $overlay.Tag
                $timer.Stop()
                $timer.Dispose()
            }
        } catch { }
        try { $overlay.Close() } catch { }
        try { $overlay.Dispose() } catch { }
    }
    $Context.IdentifyOverlays = @()
}

function New-GdIdentifyOverlay {
    param($Context, $Monitor)
    $overlay = New-Object System.Windows.Forms.Form
    $overlay.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
    $overlay.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
    $overlay.Bounds = New-Object System.Drawing.Rectangle([int]$Monitor.Left, [int]$Monitor.Top, [int]$Monitor.Width, [int]$Monitor.Height)
    $overlay.TopMost = $true
    $overlay.ShowInTaskbar = $false
    $overlay.BackColor = [System.Drawing.Color]::Black
    $overlay.Opacity = 0.86
    $overlay.KeyPreview = $true
    $label = New-Object System.Windows.Forms.Label
    $label.Dock = [System.Windows.Forms.DockStyle]::Fill
    $label.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
    $label.ForeColor = [System.Drawing.Color]::White
    $label.Font = New-GdUiFont -Size 26 -Style ([System.Drawing.FontStyle]::Bold)
    $primary = $(if ($Monitor.Primary) { "`r`nPRIMARY DISPLAY" } else { '' })
    $label.Text = "DISPLAY $($Monitor.Number)$primary`r`n$($Monitor.Width) × $($Monitor.Height)`r`n$($Monitor.Device)`r`n`r`nPress Esc or wait 3 seconds"
    $overlay.Controls.Add($label)
    $timer = New-Object System.Windows.Forms.Timer
    $timer.Interval = 3200
    $timer.Add_Tick({
        param($sender, $eventArgs)
        $sender.Stop()
        Close-GdIdentifyOverlays -Context $Context
    }.GetNewClosure())
    $overlay.Tag = $timer
    $overlay.Add_KeyDown({
        param($sender, $eventArgs)
        if ($eventArgs.KeyCode -eq [System.Windows.Forms.Keys]::Escape) {
            $eventArgs.Handled = $true
            Close-GdIdentifyOverlays -Context $Context
        }
    }.GetNewClosure())
    $overlay.Add_FormClosed({
        param($sender, $eventArgs)
        try { $timer.Stop(); $timer.Dispose() } catch { }
    }.GetNewClosure())
    return $overlay
}

function Show-GdIdentifyOverlays {
    param($Context)
    Close-GdIdentifyOverlays -Context $Context
    $monitors = @($Context.Monitors)
    if ($monitors.Count -eq 0) {
        Show-GdMessage -Context $Context -Text 'No displays were detected. Choose Refresh monitors and try again.' -Title 'Identify' -Icon Warning
        return
    }
    if ($Context.NonInteractive) {
        $Context.Messages += [pscustomobject]@{ Title = 'Identify'; Text = ("Would label $($monitors.Count) monitor(s): " + (($monitors | ForEach-Object { $_.Device }) -join ', ')); Icon = 'Information'; Buttons = 'OK' }
        return
    }
    $overlays = @()
    foreach ($monitor in $monitors) {
        $overlay = New-GdIdentifyOverlay -Context $Context -Monitor $monitor
        $overlays += $overlay
        $Context.IdentifyOverlays = $overlays
        $overlay.Show()
        $overlay.Tag.Start()
    }
    if ($overlays.Count -gt 0) {
        $overlays[$overlays.Count - 1].Activate()
    }
}

function Save-GdFormScreenshot {
    param($Context, [string]$Path)
    $form = $Context.Form
    $directory = [System.IO.Path]::GetDirectoryName($Path)
    if (-not [string]::IsNullOrEmpty($directory)) {
        [System.IO.Directory]::CreateDirectory($directory) | Out-Null
    }
    $form.Activate()
    $form.Refresh()
    [System.Windows.Forms.Application]::DoEvents()
    Start-Sleep -Milliseconds 250
    # DrawToBitmap renders the form's client content at the bitmap origin, so
    # the bitmap must be at least the client area. Using the outer form size
    # keeps the full window frame region visible and, most importantly, never
    # cuts the fixed save bar at the bottom.
    $clientWidth = [System.Math]::Max(1, $form.ClientSize.Width)
    $clientHeight = [System.Math]::Max(1, $form.ClientSize.Height)
    $bitmapWidth = [System.Math]::Max($clientWidth, [System.Math]::Max(1, $form.Width))
    $bitmapHeight = [System.Math]::Max($clientHeight, [System.Math]::Max(1, $form.Height))
    $bitmap = New-Object System.Drawing.Bitmap($bitmapWidth, $bitmapHeight)
    $captured = $false
    try {
        $form.DrawToBitmap($bitmap, (New-Object System.Drawing.Rectangle(0, 0, $bitmapWidth, $bitmapHeight)))
        $captured = $true
    } catch { $captured = $false }
    if (-not $captured) {
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        try {
            $point = $form.PointToScreen((New-Object System.Drawing.Point(0, 0)))
            $graphics.CopyFromScreen($point, (New-Object System.Drawing.Point(0, 0)), (New-Object System.Drawing.Size($clientWidth, $clientHeight)))
        } finally {
            $graphics.Dispose()
        }
    }
    $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
    return $Path
}

# ---------------------------------------------------------------------------
# Main form
# ---------------------------------------------------------------------------

function New-GdConfigForm {
    param(
        [string]$ConfigPath = '',
        $Model = $null,
        $Monitors = $null,
        [switch]$NonInteractive
    )
    Initialize-GdWinForms
    if ([string]::IsNullOrEmpty($ConfigPath)) {
        $ConfigPath = Join-Path $script:GdScriptRoot 'gd-arena-fix.ini'
    }
    $ConfigPath = [System.IO.Path]::GetFullPath($ConfigPath)
    if ($null -eq $Model) { $Model = Gd-ReadConfig -Path $ConfigPath }
    if ($null -eq $Monitors) { $Monitors = @(Get-GdMonitors) } else { $Monitors = @($Monitors) }

    $context = @{
        Model = $Model
        Monitors = $Monitors
        Path = $ConfigPath
        Palette = (Get-GdUiPalette)
        Fonts = @{
            Title = (New-GdUiFont -Size 15 -Style ([System.Drawing.FontStyle]::Bold))
            Section = (New-GdUiFont -Size 11 -Style ([System.Drawing.FontStyle]::Bold))
            Bold = (New-GdUiFont -Size 9 -Style ([System.Drawing.FontStyle]::Bold))
            Body = (New-GdUiFont -Size 9)
            Small = (New-GdUiFont -Size 8.5)
            Tiny = (New-GdUiFont -Size 8)
        }
        Controls = @{}
        RouteUi = @{}
        ControlMap = @{}
        Suppress = $true
        Dirty = $false
        BaselineSnapshot = $null
        ExternalChanged = $false
        LoadFailed = [bool]($Model.LoadErrors.Count -gt 0)
        LoadNotice = $(
            if ($Model.LoadErrors.Count -gt 0) {
                'Load failed: ' + ($Model.LoadErrors -join ' ')
            } elseif ($Model.EncodingWarning) {
                $Model.EncodingWarning
            } elseif (-not $Model.Exists -and $Model.CreatedFromDefaults) {
                'New configuration. Save to create the file.'
            } else {
                ''
            }
        )
        NonInteractive = [bool]$NonInteractive
        Messages = @()
        BackedUpPaths = @{}
        IdentifyOverlays = @()
        AllowClose = $false
        LayoutUpdating = $false
        LegacyVisible = $null
        ExternalTimer = $null
        Form = $null
        ErrorProvider = $null
        Tag = $null
    }

    $form = New-Object System.Windows.Forms.Form
    $form.AutoScaleMode = [System.Windows.Forms.AutoScaleMode]::Dpi
    $form.AutoScaleDimensions = New-Object System.Drawing.SizeF(96, 96)
    $form.Font = $context.Fonts.Body
    $form.BackColor = $context.Palette.Background
    $form.ForeColor = $context.Palette.Text
    $form.MinimumSize = New-Object System.Drawing.Size(820, 520)
    $working = [System.Windows.Forms.Screen]::PrimaryScreen.WorkingArea
    $initialWidth = [System.Math]::Min(1240, [System.Math]::Max(880, $working.Width - 80))
    $initialHeight = [System.Math]::Min(820, [System.Math]::Max(560, $working.Height - 80))
    $form.Size = New-Object System.Drawing.Size($initialWidth, $initialHeight)
    $form.StartPosition = [System.Windows.Forms.FormStartPosition]::CenterScreen
    $form.KeyPreview = $true
    $context.Form = $form
    $form.Tag = $context

    $errorProvider = New-Object System.Windows.Forms.ErrorProvider
    $errorProvider.BlinkStyle = [System.Windows.Forms.ErrorBlinkStyle]::NeverBlink
    $errorProvider.ContainerControl = $form
    $context.ErrorProvider = $errorProvider
    $context.ToolTip = New-Object System.Windows.Forms.ToolTip
    $context.ToolTip.AutoPopDelay = 12000
    $context.ToolTip.InitialDelay = 400
    $context.ToolTip.ReshowDelay = 100

    # Menu -----------------------------------------------------------------
    $menu = New-Object System.Windows.Forms.MenuStrip
    $menu.ShowItemToolTips = $true
    $fileMenu = New-Object System.Windows.Forms.ToolStripMenuItem('&File')
    $openItem = New-Object System.Windows.Forms.ToolStripMenuItem('&Open INI…')
    $openItem.ShortcutKeys = ([System.Windows.Forms.Keys]::Control -bor [System.Windows.Forms.Keys]::O)
    $reloadItem = New-Object System.Windows.Forms.ToolStripMenuItem('&Reload')
    $reloadItem.ShortcutKeys = [System.Windows.Forms.Keys]::F5
    $saveItem = New-Object System.Windows.Forms.ToolStripMenuItem('&Save')
    $saveItem.ShortcutKeys = ([System.Windows.Forms.Keys]::Control -bor [System.Windows.Forms.Keys]::S)
    $saveAsItem = New-Object System.Windows.Forms.ToolStripMenuItem('Save &As…')
    $saveAsItem.ShortcutKeys = ([System.Windows.Forms.Keys]::Control -bor [System.Windows.Forms.Keys]::Shift -bor [System.Windows.Forms.Keys]::S)
    $exitItem = New-Object System.Windows.Forms.ToolStripMenuItem('E&xit')
    $fileMenu.DropDownItems.Add($openItem) | Out-Null
    $fileMenu.DropDownItems.Add($reloadItem) | Out-Null
    $fileMenu.DropDownItems.Add((New-Object System.Windows.Forms.ToolStripSeparator)) | Out-Null
    $fileMenu.DropDownItems.Add($saveItem) | Out-Null
    $fileMenu.DropDownItems.Add($saveAsItem) | Out-Null
    $fileMenu.DropDownItems.Add((New-Object System.Windows.Forms.ToolStripSeparator)) | Out-Null
    $fileMenu.DropDownItems.Add($exitItem) | Out-Null
    $helpMenu = New-Object System.Windows.Forms.ToolStripMenuItem('&Help')
    $aboutItem = New-Object System.Windows.Forms.ToolStripMenuItem('&About')
    $helpMenu.DropDownItems.Add($aboutItem) | Out-Null
    $menu.Items.Add($fileMenu) | Out-Null
    $menu.Items.Add($helpMenu) | Out-Null
    $form.MainMenuStrip = $menu

    # Header ---------------------------------------------------------------
    $header = New-Object System.Windows.Forms.Panel
    $header.AutoSize = $true
    $header.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $header.Dock = [System.Windows.Forms.DockStyle]::Top
    $header.BackColor = [System.Drawing.Color]::White
    $header.Padding = New-Object System.Windows.Forms.Padding(16, 8, 16, 8)
    $headerLayout = New-Object System.Windows.Forms.TableLayoutPanel
    $headerLayout.AutoSize = $true
    $headerLayout.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $headerLayout.Dock = [System.Windows.Forms.DockStyle]::Top
    $headerLayout.ColumnCount = 1
    $headerLayout.RowCount = 1
    $headerLayout.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $headerLayout.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $header.Controls.Add($headerLayout)

    $titleRow = New-GdFlow
    $title = New-GdLabel -Text 'GITADORA Arena Fix' -Font $context.Fonts.Title -Color $context.Palette.Text
    $title.Margin = New-Object System.Windows.Forms.Padding(0, 0, 12, 0)
    $titleRow.Controls.Add($title)
    $headerLayout.Controls.Add($titleRow, 0, 0)

    # Banner ---------------------------------------------------------------
    $bannerPanel = New-Object System.Windows.Forms.FlowLayoutPanel
    $bannerPanel.FlowDirection = [System.Windows.Forms.FlowDirection]::TopDown
    $bannerPanel.WrapContents = $false
    $bannerPanel.AutoSize = $true
    $bannerPanel.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $bannerPanel.Dock = [System.Windows.Forms.DockStyle]::Top
    $bannerPanel.BackColor = $context.Palette.Background
    $bannerPanel.Padding = New-Object System.Windows.Forms.Padding(12, 0, 12, 0)
    $bannerPanel.Margin = New-Object System.Windows.Forms.Padding(0)
    $bannerPanel.Visible = $false
    $envBanner = New-GdLabel -Text '' -Font $context.Fonts.Small -Color $context.Palette.Info
    $envBanner.AutoSize = $true
    $envBanner.Padding = New-Object System.Windows.Forms.Padding(8, 6, 8, 6)
    $envBanner.BackColor = $context.Palette.InfoBack
    $envBanner.Margin = New-Object System.Windows.Forms.Padding(0, 4, 0, 4)
    $envBanner.Visible = $false
    $fileBanner = New-GdLabel -Text '' -Font $context.Fonts.Small -Color $context.Palette.Warning
    $fileBanner.AutoSize = $true
    $fileBanner.Padding = New-Object System.Windows.Forms.Padding(8, 6, 8, 6)
    $fileBanner.BackColor = $context.Palette.WarningBack
    $fileBanner.Margin = New-Object System.Windows.Forms.Padding(0, 4, 0, 4)
    $fileBanner.Visible = $false
    $bannerPanel.Controls.Add($envBanner)
    $bannerPanel.Controls.Add($fileBanner)
    $context.Controls.EnvBanner = $envBanner
    $context.Controls.FileBanner = $fileBanner
    $context.Controls.BannerPanel = $bannerPanel

    $validationLabel = New-GdLabel -Text '' -Font $context.Fonts.Small -Color $context.Palette.Error
    $validationLabel.AutoSize = $true
    $validationLabel.Padding = New-Object System.Windows.Forms.Padding(10, 6, 10, 6)
    $validationLabel.BackColor = $context.Palette.ErrorBack
    $validationLabel.Margin = New-Object System.Windows.Forms.Padding(12, 0, 12, 4)
    $validationLabel.Visible = $false
    $validationLabel.AccessibleName = 'Validation messages'
    $context.Controls.ValidationLabel = $validationLabel

    # Tabs -----------------------------------------------------------------
    $tabs = New-Object System.Windows.Forms.TabControl
    $tabs.Dock = [System.Windows.Forms.DockStyle]::Fill
    $tabs.Font = $context.Fonts.Body
    $tabs.Padding = New-Object System.Drawing.Point(16, 6)
    $tabs.Margin = New-Object System.Windows.Forms.Padding(12, 4, 12, 4)
    $outputTab = New-GdOutputTab -Context $context
    $renderingTab = New-GdRenderingTab -Context $context
    $tabs.TabPages.Add($outputTab) | Out-Null
    $tabs.TabPages.Add($renderingTab) | Out-Null
    $context.Controls.Tabs = $tabs

    # Bottom ---------------------------------------------------------------
    $bottom = New-Object System.Windows.Forms.Panel
    $bottom.AutoSize = $true
    $bottom.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $bottom.Dock = [System.Windows.Forms.DockStyle]::Top
    $bottom.BackColor = [System.Drawing.Color]::White
    $bottom.Padding = New-Object System.Windows.Forms.Padding(12, 4, 12, 6)
    $bottomLayout = New-Object System.Windows.Forms.TableLayoutPanel
    $bottomLayout.AutoSize = $true
    $bottomLayout.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $bottomLayout.Dock = [System.Windows.Forms.DockStyle]::Top
    $bottomLayout.ColumnCount = 1
    $bottomLayout.RowCount = 2
    $bottomLayout.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $bottomLayout.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $bottomLayout.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $bottom.Controls.Add($bottomLayout)

    $status = New-Object System.Windows.Forms.StatusStrip
    $status.Dock = [System.Windows.Forms.DockStyle]::Fill
    $status.SizingGrip = $false
    $status.BackColor = [System.Drawing.Color]::White
    $status.ForeColor = $context.Palette.Muted
    $statusPath = New-Object System.Windows.Forms.ToolStripStatusLabel
    $statusPath.Text = $ConfigPath
    $statusPath.ToolTipText = $ConfigPath
    $statusPath.Spring = $true
    $statusPath.TextAlign = [System.Drawing.ContentAlignment]::MiddleLeft
    $statusPath.AutoSize = $false
    $statusState = New-Object System.Windows.Forms.ToolStripStatusLabel
    $statusState.Text = 'Saved'
    $statusState.AutoSize = $true
    $statusValidation = New-Object System.Windows.Forms.ToolStripStatusLabel
    $statusValidation.Text = 'No validation problems'
    $statusValidation.AutoSize = $true
    $status.Items.Add($statusPath) | Out-Null
    $status.Items.Add((New-Object System.Windows.Forms.ToolStripStatusLabel('   '))) | Out-Null
    $status.Items.Add($statusState) | Out-Null
    $status.Items.Add((New-Object System.Windows.Forms.ToolStripStatusLabel('   '))) | Out-Null
    $status.Items.Add($statusValidation) | Out-Null
    $bottomLayout.Controls.Add($status, 0, 0)

    $buttonsRow = New-Object System.Windows.Forms.TableLayoutPanel
    $buttonsRow.AutoSize = $true
    $buttonsRow.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $buttonsRow.Dock = [System.Windows.Forms.DockStyle]::Fill
    $buttonsRow.ColumnCount = 2
    $buttonsRow.RowCount = 1
    $buttonsRow.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $buttonsRow.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $restartHint = New-GdLabel -Text 'Changes apply after restarting the game.' -Font $context.Fonts.Small -Color $context.Palette.Muted
    $restartHint.Anchor = [System.Windows.Forms.AnchorStyles]::Left
    $buttonsRow.Controls.Add($restartHint, 0, 0)
    $buttonFlow = New-Object System.Windows.Forms.FlowLayoutPanel
    $buttonFlow.AutoSize = $true
    $buttonFlow.AutoSizeMode = [System.Windows.Forms.AutoSizeMode]::GrowAndShrink
    $buttonFlow.WrapContents = $false
    $buttonFlow.FlowDirection = [System.Windows.Forms.FlowDirection]::LeftToRight
    $openButton = New-GdButton -Text 'Open INI…'
    $reloadButton = New-GdButton -Text 'Reload'
    $saveAsButton = New-GdButton -Text 'Save As…'
    $saveButton = New-GdButton -Text 'Save' -Font $context.Fonts.Bold
    $saveButton.BackColor = $context.Palette.Accent
    $saveButton.ForeColor = [System.Drawing.Color]::White
    $saveButton.FlatStyle = [System.Windows.Forms.FlatStyle]::Flat
    $saveButton.FlatAppearance.BorderColor = $context.Palette.AccentDark
    $saveButton.UseVisualStyleBackColor = $false
    $buttonFlow.Controls.Add($openButton)
    $buttonFlow.Controls.Add($reloadButton)
    $buttonFlow.Controls.Add($saveAsButton)
    $buttonFlow.Controls.Add($saveButton)
    $buttonsRow.Controls.Add($buttonFlow, 1, 0)
    $bottomLayout.Controls.Add($buttonsRow, 0, 1)

    $context.Controls.StatusPath = $statusPath
    $context.Controls.StatusState = $statusState
    $context.Controls.StatusValidation = $statusValidation
    $context.Controls.OpenButton = $openButton
    $context.Controls.ReloadButton = $reloadButton
    $context.Controls.SaveAsButton = $saveAsButton
    $context.Controls.SaveButton = $saveButton

    # Root layout ----------------------------------------------------------
    $root = New-Object System.Windows.Forms.TableLayoutPanel
    $root.Dock = [System.Windows.Forms.DockStyle]::Fill
    $root.ColumnCount = 1
    $root.RowCount = 5
    $root.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Percent, 100))) | Out-Null
    $root.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::AutoSize))) | Out-Null
    $root.Controls.Add($header, 0, 0)
    $root.Controls.Add($bannerPanel, 0, 1)
    $root.Controls.Add($validationLabel, 0, 2)
    $root.Controls.Add($tabs, 0, 3)
    $root.Controls.Add($bottom, 0, 4)
    $form.Controls.Add($root)
    $form.Controls.Add($menu)

    # Control map for accessible validation icons.
    $map = $context.ControlMap
    $map['display.Width'] = $context.Controls.Resolution
    $map['display.Height'] = $context.Controls.Resolution
    $map['display.Refresh'] = $context.Controls.Refresh
    $map['display.AnimationTiming'] = $context.Controls.AnimationTiming
    $map['display.DisableLive2D'] = $context.Controls.DisableLive2D
    $map['display.DisableSideCompositing'] = $context.Controls.DisableSideCompositing
    $map['display.NoteSmoothing'] = $context.Controls.NoteSmoothing
    $map['display.Diagnostics'] = $context.Controls.Diagnostics
    $map['routing.enabled'] = $context.Controls.ModeCombo
    $map['routing.missing'] = $context.Controls.MissingPolicy
    $map['file.encoding'] = $context.Controls.FileBanner
    $context.ToolTip.SetToolTip($context.Controls.MissingPolicy, 'Keep output off: an output whose saved monitor is missing stays off. Use primary monitor: the runtime falls back to the primary display and logs it.')
    $context.ToolTip.SetToolTip($context.Controls.ModeCombo, 'Custom layout: each enabled output gets its own borderless window on the monitor and rectangle you choose. Game controlled: the game uses its own windows and the output cards are inactive. Requires a restart.')
    $context.ToolTip.SetToolTip($context.Controls.DisableLive2D, 'Game controlled mode only. In Custom layout the saved value is preserved but ignored; use Render Live2D on the side cards instead.')
    $context.ToolTip.SetToolTip($context.Controls.DisableSideCompositing, 'Game controlled mode only. In Custom layout the saved value is preserved but ignored; an output that is off already skips its side compositing copies.')
    $context.ToolTip.SetToolTip($context.Controls.SaveButton, 'Validate and write the INI. This never starts or restarts the game.')
    foreach ($definition in $script:GdRoleDefinitions) {
        $ui = $context.RouteUi[$definition.Key]
        $context.ToolTip.SetToolTip($ui.MonitorCombo, 'The exact saved selector is kept. Unavailable saved monitors remain visible instead of silently switching to primary.')
        $context.ToolTip.SetToolTip($ui.FullRadio, 'Full monitor: Width and Height are saved as 0. X and Y may still offset the whole-monitor output.')
        $context.ToolTip.SetToolTip($ui.CustomRadio, 'Custom rectangle: Width and Height are 1-16384 physical pixels. X and Y are monitor-relative offsets and may be negative.')
        $context.ToolTip.SetToolTip($ui.WidthText, '0 and 0 (with Height) mean the whole monitor. Otherwise 1-16384 physical pixels.')
        $context.ToolTip.SetToolTip($ui.HeightText, '0 and 0 (with Width) mean the whole monitor. Otherwise 1-16384 physical pixels.')
        $context.ToolTip.SetToolTip($ui.FitCombo, 'Keep aspect ratio adds black bars so the image is not distorted. Stretch fills the whole rectangle and may distort it.')
        if ($null -ne $ui.RenderLive2D) {
            $context.ToolTip.SetToolTip($ui.RenderLive2D, 'Optional cabinet characters on this output only; other rendering continues. Editable while this output is off so the preference is saved for later. Inactive in Game controlled mode. An output that is off skips these characters and its side compositing copies automatically.')
        }
        if ($null -ne $ui.ResolutionCombo) {
            $context.ToolTip.SetToolTip($ui.ResolutionCombo, 'Main source render resolution. 3840 × 2160 is the game default; lower values only reduce this mod''s render cost. Each output rectangle scales this image independently.')
        }
    }
    if ($null -ne $context.Controls.RestoreRenderingDefaults) {
        $context.ToolTip.SetToolTip($context.Controls.RestoreRenderingDefaults, 'Applies the game''s own rendering values in the editor only (rendering, not your output layout). Nothing is written until you Save.')
    }
    if ($null -ne $context.Controls.Diagnostics) {
        $context.ToolTip.SetToolTip($context.Controls.Diagnostics, 'Captures save beside the DLL and may briefly pause rendering. Game default is off.')
    }
    if ($null -ne $context.Controls.Refresh) {
        $context.ToolTip.SetToolTip($context.Controls.Refresh, 'Requested game timing rate in Hz. 60 Hz is the game default; the physical scanout rate still comes from Windows, and each output screen uses its monitor''s Windows rate.')
    }
    if ($null -ne $context.Controls.AnimationTiming) {
        $context.ToolTip.SetToolTip($context.Controls.AnimationTiming, 'Animation timing level. 0 is the game''s original timing and the default; 1 corrects supported animation/effect speed; 2 also smooths movement and fades.')
    }
    if ($null -ne $context.Controls.NoteSmoothing) {
        $context.ToolTip.SetToolTip($context.Controls.NoteSmoothing, 'Smooths GuitarFreaks and DrumMania note motion above 60 Hz. Off is the game default; audio and judgment are unchanged.')
    }
    foreach ($definition in $script:GdRoleDefinitions) {
        $ui = $context.RouteUi[$definition.Key]
        $map['route.' + $definition.Key + '.Enabled'] = $ui.EnabledCheck
        $map['route.' + $definition.Key + '.Monitor'] = $ui.MonitorCombo
        $map['route.' + $definition.Key + '.X'] = $ui.XText
        $map['route.' + $definition.Key + '.Y'] = $ui.YText
        $map['route.' + $definition.Key + '.Width'] = $ui.WidthText
        $map['route.' + $definition.Key + '.Height'] = $ui.HeightText
        $map['route.' + $definition.Key + '.Size'] = $ui.WidthText
        $map['route.' + $definition.Key + '.Fit'] = $ui.FitCombo
        if ($null -ne $ui.RenderLive2D) {
            $map['route.' + $definition.Key + '.RenderLive2D'] = $ui.RenderLive2D
        }
    }

    # Event handlers -------------------------------------------------------
    $openButton.Add_Click({ param($s, $e) $null = Invoke-GdOpen -Context $context }.GetNewClosure())
    $reloadButton.Add_Click({ param($s, $e) $null = Invoke-GdReload -Context $context }.GetNewClosure())
    $saveAsButton.Add_Click({ param($s, $e) $null = Invoke-GdSaveAs -Context $context }.GetNewClosure())
    $saveButton.Add_Click({ param($s, $e) $null = Invoke-GdSave -Context $context }.GetNewClosure())
    $openItem.Add_Click({ param($s, $e) $null = Invoke-GdOpen -Context $context }.GetNewClosure())
    $reloadItem.Add_Click({ param($s, $e) $null = Invoke-GdReload -Context $context }.GetNewClosure())
    $saveItem.Add_Click({ param($s, $e) $null = Invoke-GdSave -Context $context }.GetNewClosure())
    $saveAsItem.Add_Click({ param($s, $e) $null = Invoke-GdSaveAs -Context $context }.GetNewClosure())
    $exitItem.Add_Click({ param($s, $e) $context.Form.Close() }.GetNewClosure())
    $aboutItem.Add_Click({
        param($s, $e)
        $text = "GITADORA Arena Fix configuration editor $($script:GdGuiVersion)`r`n`r`nWindows PowerShell 5.1 GUI for gd-arena-fix.`r`n`r`nDisplay and rendering changes are restart-applied. This editor never launches or restarts the game and never changes Windows display settings.`r`n`r`nConfiguration file:`r`n$($Context.Path)"
        Show-GdMessage -Context $Context -Text $text -Title 'About' -Icon Information
    }.GetNewClosure())

    $form.Add_KeyDown({
        param($sender, $eventArgs)
        if ($eventArgs.KeyCode -eq [System.Windows.Forms.Keys]::Escape -and @($Context.IdentifyOverlays).Count -gt 0) {
            $eventArgs.Handled = $true
            Close-GdIdentifyOverlays -Context $Context
        }
    }.GetNewClosure())

    $form.Add_FormClosing({
        param($sender, $eventArgs)
        if ($Context.AllowClose) { return }
        if (-not (Confirm-GdDiscard -Context $Context -Action 'close the editor')) {
            $eventArgs.Cancel = $true
            return
        }
        $Context.AllowClose = $true
        try { if ($null -ne $Context.ExternalTimer) { $Context.ExternalTimer.Stop() } } catch { }
        Close-GdIdentifyOverlays -Context $Context
    }.GetNewClosure())

    $form.Add_FormClosed({
        param($sender, $eventArgs)
        try { if ($null -ne $Context.ExternalTimer) { $Context.ExternalTimer.Stop(); $Context.ExternalTimer.Dispose() } } catch { }
        Close-GdIdentifyOverlays -Context $Context
        try { if ($null -ne $Context.ToolTip) { $Context.ToolTip.Dispose() } } catch { }
    }.GetNewClosure())

    $form.Add_Resize({
        param($sender, $eventArgs)
        $bannerWidth = [System.Math]::Max(300, $form.ClientSize.Width - 50)
        $envBanner.MaximumSize = New-Object System.Drawing.Size($bannerWidth, 0)
        $fileBanner.MaximumSize = New-Object System.Drawing.Size($bannerWidth, 0)
        $validationLabel.MaximumSize = New-Object System.Drawing.Size($bannerWidth, 0)
        if (-not $Context.Suppress) { Update-GdOutputWidths -Context $Context }
    }.GetNewClosure())

    $form.Add_Shown({
        param($sender, $eventArgs)
        Update-GdOutputWidths -Context $Context
        Update-GdCardWidths -Context $Context
        Update-GdExternalState -Context $Context
        if ($null -ne $Context.ExternalTimer) { $Context.ExternalTimer.Start() }
    }.GetNewClosure())

    $form.Add_Activated({
        param($sender, $eventArgs)
        if (-not $Context.Suppress) { Update-GdExternalState -Context $Context }
    }.GetNewClosure())

    $externalTimer = New-Object System.Windows.Forms.Timer
    $externalTimer.Interval = 2500
    $externalTimer.Add_Tick({
        param($sender, $eventArgs)
        if (-not $Context.Suppress) { Update-GdExternalState -Context $Context }
    }.GetNewClosure())
    $context.ExternalTimer = $externalTimer

    # Initial population (never writes) ------------------------------------
    $context.Suppress = $true
    try {
        Populate-GdControls -Context $context
        Refresh-GdAllMonitorChoices -Context $context
    } finally {
        $context.Suppress = $false
    }
    Update-GdOutputWidths -Context $context
    Update-GdUi -Context $context
    $context.BaselineSnapshot = Get-GdModelSnapshot -Model $context.Model
    Update-GdDirtyState -Context $context
    Update-GdBanner -Context $context
    if ($context.LoadFailed) {
        $saveButton.Enabled = $false
        $context.Controls.StatusState.Text = 'Load failed'
        $context.Controls.StatusState.ForeColor = $context.Palette.Error
    }
    return $context
}

function Show-GdConfigDialog {
    param([string]$ConfigPath = '', [switch]$NonInteractive, [string]$ScreenshotPath = '')
    $context = $null
    try {
        $context = New-GdConfigForm -ConfigPath $ConfigPath -NonInteractive:$NonInteractive
        if (-not [string]::IsNullOrEmpty($ScreenshotPath)) {
            $context.Form.Show()
            [System.Windows.Forms.Application]::DoEvents()
            $context.Form.Size = New-Object System.Drawing.Size(1280, 720)
            [System.Windows.Forms.Application]::DoEvents()
            $null = Save-GdFormScreenshot -Context $context -Path $ScreenshotPath
            $context.AllowClose = $true
            $context.Form.Close()
            $context.Form.Dispose()
            return
        }
        $null = $context.Form.ShowDialog()
    } catch {
        $message = "The configuration editor could not start.`r`n`r`n" + $_.Exception.Message
        try { [System.Windows.Forms.MessageBox]::Show($message, 'GDMOD Arena Configuration', [System.Windows.Forms.MessageBoxButtons]::OK, [System.Windows.Forms.MessageBoxIcon]::Error) | Out-Null } catch { }
        throw
    } finally {
        if ($null -ne $context) {
            try { Close-GdIdentifyOverlays -Context $context } catch { }
            try { if ($null -ne $context.ExternalTimer) { $context.ExternalTimer.Stop() } } catch { }
            try { if (-not $context.Form.IsDisposed) { $context.AllowClose = $true; $context.Form.Dispose() } } catch { }
        }
    }
}

# Entry point ---------------------------------------------------------------
if ($ConfigPath -eq '') {
    $ConfigPath = Join-Path $script:GdScriptRoot 'gd-arena-fix.ini'
}
$ConfigPath = [System.IO.Path]::GetFullPath($ConfigPath)
$isDotSourced = ($MyInvocation.InvocationName -eq '.')
if (-not $NoGui -and -not $isDotSourced) {
    Show-GdConfigDialog -ConfigPath $ConfigPath -NonInteractive:$NonInteractive -ScreenshotPath $ScreenshotPath
}
