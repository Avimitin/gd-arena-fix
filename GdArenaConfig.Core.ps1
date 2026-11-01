#requires -Version 5.1
<#
    GdArenaConfig.Core.ps1
    Reusable, GUI-free configuration model for gd-arena-fix.

    The parser intentionally mirrors the production C++ reader in
    src/routing_config.cpp and the [display] reader in src/config.h:

      * Windows profile API section lookup is case-insensitive.
      * The first matching section and the first occurrence of a key win.
        (Verified with GetPrivateProfileSectionW on Windows 10.)
      * Values are trimmed of spaces, tabs and line endings only. Quotes and
        inline comments are part of the value and are therefore invalid for
        the strict routing parser.
      * Every malformed value is reported, never replaced by a healthy default.
      * Absent keys use the mod's runtime default and are left absent on save
        unless the user changes them.

    This file has no WinForms dependency and no top-level side effects.
#>

Set-StrictMode -Version 2.0

$script:GdCoreVersion = '1.1.0'
$script:GdInvariant = [System.Globalization.CultureInfo]::InvariantCulture

$script:GdRoleDefinitions = @(
    [pscustomobject]@{ Key = 'main';  Section = 'output.main';  Label = 'Main (center)';       Short = 'Main';  Color = '#2D6CDF'; SourceWidth = 1920; SourceHeight = 1080; Description = 'Center screen: gameplay, results and menus.' },
    [pscustomobject]@{ Key = 'left';  Section = 'output.left';  Label = 'Left Live2D';        Short = 'Left';  Color = '#2E9E5B'; SourceWidth = 1080; SourceHeight = 1920; Description = 'LEFT portrait screen for side content and characters.' },
    [pscustomobject]@{ Key = 'right'; Section = 'output.right'; Label = 'Right Live2D';       Short = 'Right'; Color = '#D9822B'; SourceWidth = 1080; SourceHeight = 1920; Description = 'RIGHT portrait screen for side content and characters.' },
    [pscustomobject]@{ Key = 'touch'; Section = 'output.touch'; Label = 'Touch (selection)';  Short = 'Touch'; Color = '#8A4FD3'; SourceWidth = 800;  SourceHeight = 1280; Description = 'SMALL portrait screen; accepts selection input.' }
)

$script:GdDisplayKeys = @(
    'Width', 'Height', 'Refresh', 'DisableLive2D', 'DisableSideCompositing',
    'AnimationTiming', 'Diagnostics', 'NoteSmoothing'
)
$script:GdRoutingKeys = @('Enabled', 'MissingMonitor')
$script:GdRouteKeys = @('Enabled', 'Monitor', 'X', 'Y', 'Width', 'Height', 'Fit')
# Only the two side outputs draw optional cabinet characters. The key is not
# interpreted for main or touch, so it stays an unknown (preserved) key there.
$script:GdRenderLive2DRouteKeys = @('left', 'right')
$script:GdSupportedResolutions = @(
    [pscustomobject]@{ Width = 1280; Height = 720;  Label = '1280 × 720 (720p)';   Note = '' },
    [pscustomobject]@{ Width = 1920; Height = 1080; Label = '1920 × 1080 (1080p)'; Note = '' },
    [pscustomobject]@{ Width = 2560; Height = 1440; Label = '2560 × 1440 (1440p)'; Note = '' },
    # The game's own main-screen render size. Lower sizes are this mod's
    # reduced-render options and stay fully selectable.
    [pscustomobject]@{ Width = 3840; Height = 2160; Label = '3840 × 2160 (4K)';    Note = 'Game default' }
)

function Gd-Trim {
    param([AllowNull()][object]$Value)
    if ($null -eq $Value) { return $null }
    return ([string]$Value).Trim([char[]](0x20, 0x09, 0x0D, 0x0A))
}

function Gd-IsBlank {
    param([AllowNull()][object]$Value)
    if ($null -eq $Value) { return $true }
    return ((Gd-Trim $Value).Length -eq 0)
}

function Gd-FormatInvariant {
    param([object]$Value)
    if ($null -eq $Value) { return '' }
    if ($Value -is [bool]) { if ($Value) { return '1' } else { return '0' } }
    if ($Value -is [string]) { return $Value }
    return ([System.Convert]::ToString($Value, $script:GdInvariant))
}

function Gd-NewField {
    param(
        [string]$Name,
        [string]$Section,
        [bool]$Present,
        [AllowNull()][object]$Raw,
        [object]$Default,
        [string]$Kind
    )
    return [pscustomobject]@{
        Name       = $Name
        Section    = $Section
        Present    = $Present
        Raw        = $(if ($Present -and $null -ne $Raw) { [string]$Raw } else { $null })
        OriginalPresent = $Present
        OriginalRaw = $(if ($Present -and $null -ne $Raw) { [string]$Raw } else { $null })
        Default    = $Default
        Kind       = $Kind
        Value      = $Default
        Valid      = $true
        Error      = $null
        UsingDefault = (-not $Present)
        Touched    = $false
    }
}

function Gd-CloneField {
    param($Field)
    return [pscustomobject]@{
        Name = $Field.Name; Section = $Field.Section; Present = $Field.Present
        Raw = $Field.Raw; OriginalPresent = $Field.OriginalPresent; OriginalRaw = $Field.OriginalRaw
        Default = $Field.Default; Kind = $Field.Kind
        Value = $Field.Value; Valid = $Field.Valid; Error = $Field.Error
        UsingDefault = $Field.UsingDefault; Touched = $Field.Touched
    }
}

function Gd-RouteSupportsRenderLive2D {
    param([string]$Key)
    foreach ($candidate in $script:GdRenderLive2DRouteKeys) {
        if ($candidate -eq $Key) { return $true }
    }
    return $false
}

function Gd-NewRoute {
    param($Definition)
    $supportsRenderLive2D = (Gd-RouteSupportsRenderLive2D $Definition.Key)
    return [pscustomobject]@{
        Key            = $Definition.Key
        Section        = $Definition.Section
        Label          = $Definition.Label
        Short          = $Definition.Short
        Color          = $Definition.Color
        Description    = $Definition.Description
        SourceWidth    = $Definition.SourceWidth
        SourceHeight   = $Definition.SourceHeight
        SectionPresent = $false
        HasRenderLive2D = $supportsRenderLive2D
        Enabled        = (Gd-NewField 'Enabled' $Definition.Section $false $null $false 'bool')
        Monitor        = (Gd-NewField 'Monitor' $Definition.Section $false $null '' 'selector')
        X              = (Gd-NewField 'X' $Definition.Section $false $null 0 'signed')
        Y              = (Gd-NewField 'Y' $Definition.Section $false $null 0 'signed')
        Width          = (Gd-NewField 'Width' $Definition.Section $false $null 0 'unsigned')
        Height         = (Gd-NewField 'Height' $Definition.Section $false $null 0 'unsigned')
        Fit            = (Gd-NewField 'Fit' $Definition.Section $false $null 'contain' 'fit')
        RenderLive2D   = $(if ($supportsRenderLive2D) { Gd-NewField 'RenderLive2D' $Definition.Section $false $null $true 'bool' } else { $null })
        Mode           = 'full'
        PairValid      = $true
        PairError      = $null
    }
}

function Gd-NewModel {
    param([string]$Path)
    $model = [pscustomobject]@{
        Path             = $Path
        Exists           = $false
        Loaded           = $false
        CreatedFromDefaults = $false
        SourceText       = $null
        Lines            = @()
        Newline          = "`r`n"
        FinalNewline     = $true
        Encoding         = 'ansi'
        EncodingLabel    = 'ANSI'
        EncodingCompatible = $true
        EncodingWarning  = $null
        Sections         = @()
        SectionMap       = @{}
        Duplicates       = @()
        LoadErrors       = @()
        LoadWarnings     = @()
        Fingerprint      = $null
        Display          = [pscustomobject]@{
            Width                  = (Gd-NewField 'Width' 'display' $false $null 1920 'display-width')
            Height                 = (Gd-NewField 'Height' 'display' $false $null 1080 'display-height')
            Refresh                = (Gd-NewField 'Refresh' 'display' $false $null 60 'display-refresh')
            DisableLive2D          = (Gd-NewField 'DisableLive2D' 'display' $false $null $true 'display-bool')
            DisableSideCompositing = (Gd-NewField 'DisableSideCompositing' 'display' $false $null $true 'display-bool')
            AnimationTiming        = (Gd-NewField 'AnimationTiming' 'display' $false $null 0 'display-animation')
            Diagnostics            = (Gd-NewField 'Diagnostics' 'display' $false $null $false 'display-bool')
            NoteSmoothing          = (Gd-NewField 'NoteSmoothing' 'display' $false $null $true 'display-bool')
        }
        Routing          = [pscustomobject]@{
            SectionPresent = $false
            Enabled        = (Gd-NewField 'Enabled' 'outputs' $false $null $false 'bool')
            MissingMonitor = (Gd-NewField 'MissingMonitor' 'outputs' $false $null 'disable' 'missing')
            Routes         = [ordered]@{}
        }
        Validation       = [pscustomobject]@{ Errors = @(); Warnings = @(); Notice = $null }
        View             = $null
    }
    foreach ($definition in $script:GdRoleDefinitions) {
        $model.Routing.Routes[$definition.Key] = (Gd-NewRoute $definition)
    }
    return $model
}

function Gd-MarkFieldValue {
    param($Field, [string]$Text)
    $Field.Present = $true
    $Field.Raw = $Text
    $Field.OriginalPresent = $true
    $Field.OriginalRaw = $Text
    $Field.Touched = $false
}

# ---------------------------------------------------------------------------
# Game rendering defaults
# ---------------------------------------------------------------------------
#
# The game's own rendering values, not this mod's tuned preset. From the
# shipped gdxg.dll (D:\M32-007-2025122301\contents\modules\gdxg.dll,
# SHA256 0ed4aabc...0fd32c):
#   * 3840x2160 main screen: the game hands its Live2D renderer a six-entry
#     screen table whose first entry is the main screen at 3840x2160 (constant
#     0x18066A5E0, bound per frame as role 0 at 0x1801A4932), and it builds the
#     role-0 window at 3840x2160. 1080p/1440p are this mod's reduced-render
#     options.
#   * 60 Hz timing baseline: the game's frame loop and animation/effect clocks
#     were authored for 60 Hz. The frame wait at 0x1801A39F1 (a fixed QPC delta)
#     is only patched out by this mod above 60 Hz, and the timing model counts
#     in 60 Hz units. That makes 60 the original game timing baseline; it is a
#     software/timing fact, not a claim about any cabinet monitor and not a
#     forced refresh. Physical refresh always comes from Windows: the game's own
#     fullscreen-rate default is read from the current desktop display mode
#     (sub_18041B400 -> IDirect3D9Ex::GetAdapterDisplayMode, +64 vtable), so it
#     simply follows the desktop.
#   * AnimationTiming 0, NoteSmoothing 0, Diagnostics 0 and both legacy side
#     disables 0 mean "no mod enhancement": original animation timing, original
#     note drawing, no extra logging, and the game's own Live2D characters.
#
# This table is only used for the packaged INI, a target that does not exist
# yet, and the editor's "Restore game rendering defaults" action. It is
# deliberately different from the runtime fallbacks for absent keys in an
# existing file (src/config.h: 1920x1080, 60 Hz, AnimationTiming 0,
# NoteSmoothing 1, both legacy disables 1); those stay unchanged so old files
# keep behaving exactly as before.
$script:GdGameRenderingDefaults = [ordered]@{
    Width                  = '3840'
    Height                 = '2160'
    Refresh                = '60'
    DisableLive2D          = '0'
    DisableSideCompositing = '0'
    AnimationTiming        = '0'
    Diagnostics            = '0'
    NoteSmoothing          = '0'
}

function Test-GdFieldMatchesText {
    # True when the field already resolves to the requested text, so a restore
    # leaves the explicit raw value (and therefore the file) untouched.
    param($Field, [string]$Text)
    if (-not [bool]$Field.Valid) { return $false }
    switch ($Field.Kind) {
        'bool' { return ([bool]$Field.Value -eq ($Text -eq '1')) }
        'display-bool' { return ([bool]$Field.Value -eq ($Text -eq '1')) }
        default { return ((Gd-FormatInvariant $Field.Value) -ceq $Text) }
    }
}

function Set-GdGameRenderingDefaults {
    # Applies the game's own rendering values in memory. Routing state, monitor
    # selectors, route geometry, legacy routing keys and unknown keys are never
    # touched, and nothing is written: the caller saves explicitly afterwards.
    # Returns $true when at least one value changed.
    param($Model)
    $changed = $false
    foreach ($key in $script:GdGameRenderingDefaults.Keys) {
        $field = $Model.Display.$key
        $target = [string]$script:GdGameRenderingDefaults[$key]
        if (Test-GdFieldMatchesText -Field $field -Text $target) { continue }
        $field.Present = $true
        $field.Raw = $target
        $field.Touched = $true
        switch ($field.Kind) {
            'bool' { $field.Value = ($target -eq '1') }
            'display-bool' { $field.Value = ($target -eq '1') }
            default { $field.Value = [uint64]$target }
        }
        # The target values are valid by construction. Clearing the stale error
        # state here matters because a caller may populate controls from the
        # model before the next full validation pass: an invalid saved value
        # must not keep showing an "invalid" selection after the restore.
        $field.Valid = $true
        $field.Error = $null
        $changed = $true
    }
    # The optional cabinet characters are game content, so the game default is
    # to draw them on both side outputs. Enabled/layout/monitor stay as saved.
    foreach ($key in $script:GdRenderLive2DRouteKeys) {
        $route = $Model.Routing.Routes[$key]
        if ($null -eq $route -or -not $route.HasRenderLive2D) { continue }
        $field = $route.RenderLive2D
        if (Test-GdFieldMatchesText -Field $field -Text '1') { continue }
        $field.Present = $true
        $field.Raw = '1'
        $field.Touched = $true
        $field.Value = $true
        $field.Valid = $true
        $field.Error = $null
        $changed = $true
    }
    return $changed
}

function Set-GdFriendlyDefaults {
    param($Model)
    # Used only when the target INI does not exist yet. These values mirror the
    # shipped gd-arena-fix.ini, so a first save produces the same setup: the
    # game's own rendering values (3840x2160, 60 Hz, original animation timing,
    # original note drawing, no extra logging, side characters on) plus routing
    # on with the main output on the primary display and the other outputs off.
    #
    # The fields are marked present so Save writes them explicitly. Absent keys
    # in an existing file keep the runtime's conservative fallbacks, but a first
    # save writes the game values instead of silently leaving the mod's
    # reductions in place.
    foreach ($key in $script:GdGameRenderingDefaults.Keys) {
        Gd-MarkFieldValue -Field $Model.Display.$key -Text ([string]$script:GdGameRenderingDefaults[$key])
    }

    Gd-MarkFieldValue -Field $Model.Routing.Enabled -Text '1'
    Gd-MarkFieldValue -Field $Model.Routing.MissingMonitor -Text 'disable'

    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $Model.Routing.Routes[$definition.Key]
        $enabled = $(if ($definition.Key -eq 'main') { '1' } else { '0' })
        Gd-MarkFieldValue -Field $route.Enabled -Text $enabled
        Gd-MarkFieldValue -Field $route.Monitor -Text 'primary'
        Gd-MarkFieldValue -Field $route.X -Text '0'
        Gd-MarkFieldValue -Field $route.Y -Text '0'
        Gd-MarkFieldValue -Field $route.Width -Text '0'
        Gd-MarkFieldValue -Field $route.Height -Text '0'
        Gd-MarkFieldValue -Field $route.Fit -Text 'contain'
        if ($route.HasRenderLive2D) {
            Gd-MarkFieldValue -Field $route.RenderLive2D -Text '1'
        }
    }
    $Model.CreatedFromDefaults = $true
    # A newly created file gets one short header; every value below is written
    # explicitly because the fields are marked present.
    $Model.Lines = @('; New configuration created by gd-arena-config.ps1: the game''s own rendering values with output routing on. Restart the game after saving.')
}

# ---------------------------------------------------------------------------
# Text and encoding
# ---------------------------------------------------------------------------

function Gd-DetectNewline {
    param([string]$Text)
    if ($Text.Contains("`r`n")) { return "`r`n" }
    if ($Text.Contains("`n")) { return "`n" }
    if ($Text.Contains("`r")) { return "`r" }
    return "`r`n"
}

function Gd-SplitLines {
    param([string]$Text)
    if ([string]::IsNullOrEmpty($Text)) { return @() }
    $normalized = $Text.Replace("`r`n", "`n").Replace("`r", "`n")
    $lines = $normalized.Split([char[]]"`n")
    if ($lines.Count -gt 0 -and $lines[$lines.Count - 1] -eq '') {
        if ($lines.Count -eq 1) { return @() }
        $lines = $lines[0..($lines.Count - 2)]
    }
    return @($lines)
}

function Gd-DecodeIniBytes {
    param([byte[]]$Bytes)
    $result = [pscustomobject]@{
        Text = ''; Encoding = 'ansi'; Label = 'ANSI'; Compatible = $true; Warning = $null
    }
    if ($null -eq $Bytes -or $Bytes.Length -eq 0) {
        return $result
    }
    if ($Bytes.Length -ge 3 -and $Bytes[0] -eq 0xEF -and $Bytes[1] -eq 0xBB -and $Bytes[2] -eq 0xBF) {
        $utf8 = [System.Text.UTF8Encoding]::new($false, $true)
        try { $result.Text = $utf8.GetString($Bytes, 3, $Bytes.Length - 3) }
        catch { throw "The INI starts with a UTF-8 byte-order mark but is not valid UTF-8: $($_.Exception.Message)" }
        $result.Encoding = 'utf8bom'
        $result.Label = 'UTF-8 with BOM'
        $result.Compatible = $false
        $result.Warning = 'This file has a UTF-8 byte-order mark. The Windows profile API cannot read such a file, so the mod currently sees defaults. Saving will rewrite it as UTF-16 LE.'
        return $result
    }
    if ($Bytes.Length -ge 2 -and $Bytes[0] -eq 0xFF -and $Bytes[1] -eq 0xFE) {
        $result.Text = [System.Text.Encoding]::Unicode.GetString($Bytes, 2, $Bytes.Length - 2)
        $result.Encoding = 'utf16le'
        $result.Label = 'UTF-16 LE'
        return $result
    }
    if ($Bytes.Length -ge 2 -and $Bytes[0] -eq 0xFE -and $Bytes[1] -eq 0xFF) {
        $result.Text = [System.Text.Encoding]::BigEndianUnicode.GetString($Bytes, 2, $Bytes.Length - 2)
        $result.Encoding = 'utf16be'
        $result.Label = 'UTF-16 BE'
        $result.Compatible = $false
        $result.Warning = 'This file is UTF-16 big-endian. The Windows profile API expects UTF-16 little-endian; saving will convert it.'
        return $result
    }
    # No BOM. Try strict UTF-8; pure ASCII is byte-identical to ANSI.
    $utf8Strict = [System.Text.UTF8Encoding]::new($false, $true)
    $isUtf8 = $false
    $utf8Text = $null
    try {
        $utf8Text = $utf8Strict.GetString($Bytes)
        $isUtf8 = $true
    } catch {
        $isUtf8 = $false
    }
    if ($isUtf8) {
        $hasNonAscii = $false
        foreach ($ch in $utf8Text.ToCharArray()) {
            if ([int][char]$ch -gt 127) { $hasNonAscii = $true; break }
        }
        if (-not $hasNonAscii) {
            $result.Text = $utf8Text
            $result.Encoding = 'ansi'
            $result.Label = 'ANSI / ASCII'
            return $result
        }
        $result.Text = $utf8Text
        $result.Encoding = 'utf8'
        $result.Label = 'UTF-8 without BOM'
        $result.Compatible = $false
        $result.Warning = 'This file is UTF-8 without a BOM. The Windows profile API interprets it as ANSI, so non-ASCII text may differ in game. Saving will use UTF-16 LE when needed.'
        return $result
    }
    $ansi = [System.Text.Encoding]::Default
    $result.Text = $ansi.GetString($Bytes)
    $result.Encoding = 'ansi'
    $result.Label = 'ANSI (system code page)'
    return $result
}

function Gd-ReadTextFile {
    param([string]$Path)
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    $decoded = Gd-DecodeIniBytes -Bytes $bytes
    return [pscustomobject]@{
        Text = $decoded.Text
        Encoding = $decoded.Encoding
        EncodingLabel = $decoded.Label
        EncodingCompatible = $decoded.Compatible
        EncodingWarning = $decoded.Warning
        Bytes = $bytes
    }
}

function Gd-EncodeIniText {
    param([string]$Text, [string]$PreferredEncoding)
    # The Windows profile API is only guaranteed to read ANSI (system code
    # page) and UTF-16 LE with a BOM. UTF-8 BOM files are not read at all.
    $ansi = [System.Text.Encoding]::Default
    $utf16 = [System.Text.Encoding]::Unicode
    $canAnsi = $true
    try {
        $roundTrip = $ansi.GetString($ansi.GetBytes($Text))
        if ($roundTrip -cne $Text) { $canAnsi = $false }
    } catch {
        $canAnsi = $false
    }
    if ($PreferredEncoding -eq 'utf16le') {
        $payload = $utf16.GetPreamble() + $utf16.GetBytes($Text)
        return [pscustomobject]@{ Bytes = $payload; Encoding = 'utf16le'; Label = 'UTF-16 LE' }
    }
    if ($canAnsi) {
        return [pscustomobject]@{ Bytes = $ansi.GetBytes($Text); Encoding = 'ansi'; Label = 'ANSI (system code page)' }
    }
    $payload = $utf16.GetPreamble() + $utf16.GetBytes($Text)
    return [pscustomobject]@{ Bytes = $payload; Encoding = 'utf16le'; Label = 'UTF-16 LE' }
}

# ---------------------------------------------------------------------------
# INI structure
# ---------------------------------------------------------------------------

function Gd-GetSectionOccurrences {
    param([string[]]$Lines)
    $sections = @()
    $current = $null
    for ($i = 0; $i -lt $Lines.Count; $i++) {
        $line = $Lines[$i]
        $trimmed = Gd-Trim $line
        if ($trimmed.Length -ge 2 -and $trimmed[0] -eq '[' -and $trimmed[$trimmed.Length - 1] -eq ']') {
            $name = Gd-Trim ($trimmed.Substring(1, $trimmed.Length - 2))
            $current = [pscustomobject]@{
                Name = $name
                Lower = $name.ToLowerInvariant()
                HeaderIndex = $i
                HeaderLine = $line
                Body = @()
                EndIndex = $i
            }
            $sections += $current
            continue
        }
        if ($null -ne $current) {
            $current.Body += $line
            $current.EndIndex = $i
        }
    }
    return $sections
}

function Gd-GetEffectiveSection {
    param([string[]]$Lines, [string]$Name)
    $occurrences = @(Gd-GetSectionOccurrences -Lines $Lines)
    $wanted = $Name.ToLowerInvariant()
    $values = @{}
    $found = $null
    $duplicates = @()
    foreach ($section in $occurrences) {
        if ($section.Lower -ne $wanted) { continue }
        if ($null -eq $found) {
            $found = $section
            foreach ($line in $section.Body) {
                $trimmed = Gd-Trim $line
                if ($trimmed.Length -eq 0) { continue }
                if ($trimmed[0] -eq ';') { continue }
                $equals = $trimmed.IndexOf('=')
                if ($equals -le 0) { continue }
                $key = Gd-Trim ($trimmed.Substring(0, $equals))
                if ([string]::IsNullOrEmpty($key)) { continue }
                $value = Gd-Trim ($trimmed.Substring($equals + 1))
                if ($values.ContainsKey($key)) {
                    $duplicates += [pscustomobject]@{ Section = $section.Name; Key = $key; Kept = $values[$key]; Ignored = $value }
                    continue
                }
                $values[$key] = $value
            }
        } else {
            $duplicates += [pscustomobject]@{ Section = $section.Name; Key = '<section>'; Kept = $found.Name; Ignored = $section.Name }
        }
    }
    return [pscustomobject]@{
        Present = ($null -ne $found)
        Section = $found
        Values = $values
        Duplicates = $duplicates
    }
}

function Gd-SetFieldFromSection {
    param($Model, $Field, $SectionInfo)
    $Field.Present = [bool]$SectionInfo.Values.ContainsKey($Field.Name)
    if ($Field.Present) {
        $Field.Raw = [string]$SectionInfo.Values[$Field.Name]
    } else {
        $Field.Raw = $null
    }
    $Field.OriginalPresent = $Field.Present
    $Field.OriginalRaw = $Field.Raw
    $Field.Touched = $false
}

function Gd-ReadConfig {
    param([string]$Path)
    $model = Gd-NewModel -Path $Path
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        # A missing target starts from the friendly first-run setup but is not
        # written until the user saves. Existing files, even empty ones, keep
        # the runtime fallbacks and are never migrated automatically.
        Set-GdFriendlyDefaults -Model $model
        $model.Loaded = $true
        $model.Fingerprint = Get-GdFileFingerprint -Path $Path
        $null = Update-GdModel -Model $model -Monitors @()
        return $model
    }
    try {
        $file = Gd-ReadTextFile -Path $Path
    } catch {
        $model.LoadErrors += ("Cannot read the INI: " + $_.Exception.Message)
        return $model
    }
    $model.Exists = $true
    $model.Loaded = $true
    $model.SourceText = $file.Text
    $model.Newline = Gd-DetectNewline ($file.Text)
    $model.FinalNewline = ($file.Text.EndsWith("`n") -or $file.Text.EndsWith("`r"))
    $model.Lines = @(Gd-SplitLines $file.Text)
    $model.Encoding = $file.Encoding
    $model.EncodingLabel = $file.EncodingLabel
    $model.EncodingCompatible = $file.EncodingCompatible
    $model.EncodingWarning = $file.EncodingWarning
    $model.Fingerprint = Get-GdFileFingerprint -Path $Path
    $model.Sections = @(Gd-GetSectionOccurrences -Lines $model.Lines)
    foreach ($section in $model.Sections) {
        if (-not $model.SectionMap.ContainsKey($section.Lower)) {
            $model.SectionMap[$section.Lower] = $section
        }
    }
    if ($model.EncodingWarning) {
        $model.LoadWarnings += $model.EncodingWarning
    }

    $displayInfo = Gd-GetEffectiveSection -Lines $model.Lines -Name 'display'
    foreach ($key in $script:GdDisplayKeys) {
        Gd-SetFieldFromSection -Model $model -Field $model.Display.$key -SectionInfo $displayInfo
    }
    $model.Duplicates = @($displayInfo.Duplicates)

    $outputsInfo = Gd-GetEffectiveSection -Lines $model.Lines -Name 'outputs'
    $model.Routing.SectionPresent = $outputsInfo.Present
    Gd-SetFieldFromSection -Model $model -Field $model.Routing.Enabled -SectionInfo $outputsInfo
    Gd-SetFieldFromSection -Model $model -Field $model.Routing.MissingMonitor -SectionInfo $outputsInfo
    $model.Duplicates += @($outputsInfo.Duplicates)

    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $model.Routing.Routes[$definition.Key]
        $info = Gd-GetEffectiveSection -Lines $model.Lines -Name $definition.Section
        $route.SectionPresent = $info.Present
        Gd-SetFieldFromSection -Model $model -Field $route.Enabled -SectionInfo $info
        Gd-SetFieldFromSection -Model $model -Field $route.Monitor -SectionInfo $info
        Gd-SetFieldFromSection -Model $model -Field $route.X -SectionInfo $info
        Gd-SetFieldFromSection -Model $model -Field $route.Y -SectionInfo $info
        Gd-SetFieldFromSection -Model $model -Field $route.Width -SectionInfo $info
        Gd-SetFieldFromSection -Model $model -Field $route.Height -SectionInfo $info
        Gd-SetFieldFromSection -Model $model -Field $route.Fit -SectionInfo $info
        if ($route.HasRenderLive2D) {
            Gd-SetFieldFromSection -Model $model -Field $route.RenderLive2D -SectionInfo $info
        }
        $model.Duplicates += @($info.Duplicates)
    }

    $null = Update-GdModel -Model $model -Monitors @()
    return $model
}

# ---------------------------------------------------------------------------
# Strict value parsing (mirrors src/routing_config.cpp and src/config.h)
# ---------------------------------------------------------------------------

function Gd-ParseUnsignedStrict {
    param([AllowNull()][string]$Text, [uint64]$Maximum, [string]$Name)
    if ($null -eq $Text -or $Text.Length -eq 0) {
        return [pscustomobject]@{ Valid = $false; Value = [uint64]0; Error = "$Name is empty; expected a decimal integer" }
    }
    if ($Text.Length -gt 10) {
        return [pscustomobject]@{ Valid = $false; Value = [uint64]0; Error = "$Name is too long; expected at most 10 digits" }
    }
    foreach ($ch in $Text.ToCharArray()) {
        if ($ch -lt '0' -or $ch -gt '9') {
            return [pscustomobject]@{ Valid = $false; Value = [uint64]0; Error = "$Name is not an unsigned decimal integer" }
        }
    }
    $value = [uint64]0
    if (-not [uint64]::TryParse($Text, [System.Globalization.NumberStyles]::None, $script:GdInvariant, [ref]$value)) {
        return [pscustomobject]@{ Valid = $false; Value = [uint64]0; Error = "$Name is not an unsigned decimal integer" }
    }
    if ($value -gt $Maximum) {
        return [pscustomobject]@{ Valid = $false; Value = $value; Error = "$Name must be between 0 and $Maximum" }
    }
    return [pscustomobject]@{ Valid = $true; Value = $value; Error = $null }
}

function Gd-ParseSignedStrict {
    param([AllowNull()][string]$Text, [int64]$Minimum, [int64]$Maximum, [string]$Name)
    if ($null -eq $Text -or $Text.Length -eq 0) {
        return [pscustomobject]@{ Valid = $false; Value = [int64]0; Error = "$Name is empty; expected a signed decimal integer" }
    }
    if ($Text.Length -gt 11) {
        return [pscustomobject]@{ Valid = $false; Value = [int64]0; Error = "$Name is too long; expected at most 11 characters" }
    }
    $index = 0
    if ($Text[0] -eq '+' -or $Text[0] -eq '-') { $index = 1 }
    if ($index -ge $Text.Length) {
        return [pscustomobject]@{ Valid = $false; Value = [int64]0; Error = "$Name is not a signed decimal integer" }
    }
    for ($i = $index; $i -lt $Text.Length; $i++) {
        $ch = $Text[$i]
        if ($ch -lt '0' -or $ch -gt '9') {
            return [pscustomobject]@{ Valid = $false; Value = [int64]0; Error = "$Name is not a signed decimal integer" }
        }
    }
    $value = [int64]0
    if (-not [int64]::TryParse($Text, [System.Globalization.NumberStyles]::Integer, $script:GdInvariant, [ref]$value)) {
        return [pscustomobject]@{ Valid = $false; Value = [int64]0; Error = "$Name is not a signed decimal integer" }
    }
    if ($value -lt $Minimum -or $value -gt $Maximum) {
        return [pscustomobject]@{ Valid = $false; Value = $value; Error = "$Name must be between $Minimum and $Maximum" }
    }
    return [pscustomobject]@{ Valid = $true; Value = $value; Error = $null }
}

function Gd-ParseRoutingBool {
    param([AllowNull()][string]$Text, [string]$Name, [bool]$Present, [bool]$Default = $false)
    if (-not $Present) {
        return [pscustomobject]@{ Valid = $true; Value = $Default; Error = $null }
    }
    if ($Text -ceq '0') { return [pscustomobject]@{ Valid = $true; Value = $false; Error = $null } }
    if ($Text -ceq '1') { return [pscustomobject]@{ Valid = $true; Value = $true; Error = $null } }
    if ($null -eq $Text -or $Text.Length -eq 0) {
        return [pscustomobject]@{ Valid = $false; Value = $false; Error = "$Name is empty; expected 0 or 1" }
    }
    return [pscustomobject]@{ Valid = $false; Value = $false; Error = "$Name must be exactly 0 or 1" }
}

function Gd-ParseDisplayBool {
    param([AllowNull()][string]$Text, [string]$Name, [bool]$Present, [bool]$Default)
    if (-not $Present) {
        return [pscustomobject]@{ Valid = $true; Value = $Default; Error = $null }
    }
    if ($Text -ceq '0') { return [pscustomobject]@{ Valid = $true; Value = $false; Error = $null } }
    if ($Text -ceq '1') { return [pscustomobject]@{ Valid = $true; Value = $true; Error = $null } }
    if ($null -eq $Text -or $Text.Length -eq 0) {
        return [pscustomobject]@{ Valid = $false; Value = $Default; Error = "$Name is empty; expected 0 or 1" }
    }
    $numeric = [int64]0
    if ([int64]::TryParse($Text, [System.Globalization.NumberStyles]::Integer, $script:GdInvariant, [ref]$numeric)) {
        $effective = ($numeric -ne 0)
        return [pscustomobject]@{ Valid = $false; Value = $effective; Error = "$Name is '$Text'; the mod treats any non-zero integer as on. Enter 0 or 1 to make it explicit." }
    }
    return [pscustomobject]@{ Valid = $false; Value = $Default; Error = "$Name is '$Text'; expected 0 or 1" }
}

function Gd-ParseFit {
    param([AllowNull()][string]$Text, [bool]$Present)
    if (-not $Present) {
        return [pscustomobject]@{ Valid = $true; Value = 'contain'; Error = $null }
    }
    if ($null -eq $Text -or $Text.Length -eq 0) {
        return [pscustomobject]@{ Valid = $false; Value = 'contain'; Error = 'Fit is empty; expected contain or stretch' }
    }
    if ($Text -ieq 'contain') { return [pscustomobject]@{ Valid = $true; Value = 'contain'; Error = $null } }
    if ($Text -ieq 'stretch') { return [pscustomobject]@{ Valid = $true; Value = 'stretch'; Error = $null } }
    return [pscustomobject]@{ Valid = $false; Value = 'contain'; Error = "Fit must be contain or stretch (found '$Text')" }
}

function Gd-ParseMissingPolicy {
    param([AllowNull()][string]$Text, [bool]$Present)
    if (-not $Present) {
        return [pscustomobject]@{ Valid = $true; Value = 'disable'; Error = $null }
    }
    if ($null -eq $Text -or $Text.Length -eq 0) {
        return [pscustomobject]@{ Valid = $false; Value = 'disable'; Error = 'MissingMonitor is empty; expected disable or primary' }
    }
    if ($Text -ieq 'disable') { return [pscustomobject]@{ Valid = $true; Value = 'disable'; Error = $null } }
    if ($Text -ieq 'primary') { return [pscustomobject]@{ Valid = $true; Value = 'primary'; Error = $null } }
    return [pscustomobject]@{ Valid = $false; Value = 'disable'; Error = "MissingMonitor must be disable or primary (found '$Text')" }
}

function Gd-ClassifySelector {
    param([AllowNull()][string]$Selector)
    if ($null -eq $Selector -or $Selector.Length -eq 0) { return 'invalid' }
    if ($Selector -ieq 'primary') { return 'primary' }
    $prefix = '\\.\DISPLAY'
    if ($Selector.Length -gt $prefix.Length -and $Selector.Substring(0, $prefix.Length) -ieq $prefix) {
        $digits = $Selector.Substring($prefix.Length)
        if ($digits.Length -eq 1 -and $digits -eq '0') { return 'invalid' }
        foreach ($ch in $digits.ToCharArray()) {
            if ($ch -lt '0' -or $ch -gt '9') { return 'invalid' }
        }
        return 'device'
    }
    if ($Selector.Length -gt 4 -and $Selector.Substring(0, 4) -ceq '\\?\') {
        return 'target'
    }
    return 'invalid'
}

function Gd-SelectorDisplay {
    param([AllowNull()][string]$Selector)
    if ([string]::IsNullOrEmpty($Selector)) { return '(not selected)' }
    return $Selector
}

# ---------------------------------------------------------------------------
# Derived model validation
# ---------------------------------------------------------------------------

function Gd-AddValidationMessage {
    param($Model, [string]$Severity, [string]$Scope, [string]$Message, [string]$ControlKey, [string]$Role = '')
    $entry = [pscustomobject]@{
        Severity = $Severity
        Scope = $Scope
        Message = $Message
        ControlKey = $ControlKey
        Role = $Role
    }
    if ($Severity -eq 'Error') {
        $Model.Validation.Errors += $entry
    } else {
        $Model.Validation.Warnings += $entry
    }
}

function Gd-UpdateDisplayFields {
    param($Model)
    $display = $Model.Display
    $width = Gd-ParseUnsignedStrict -Text $display.Width.Raw -Maximum ([uint64]4294967295) -Name 'Width'
    if (-not $display.Width.Present -and -not $display.Width.Touched) {
        $width = [pscustomobject]@{ Valid = $true; Value = [uint64]$display.Width.Default; Error = $null }
    }
    $height = Gd-ParseUnsignedStrict -Text $display.Height.Raw -Maximum ([uint64]4294967295) -Name 'Height'
    if (-not $display.Height.Present -and -not $display.Height.Touched) {
        $height = [pscustomobject]@{ Valid = $true; Value = [uint64]$display.Height.Default; Error = $null }
    }
    $display.Width.Value = [uint64]$width.Value
    $display.Width.Valid = [bool]$width.Valid
    $display.Width.Error = $width.Error
    $display.Height.Value = [uint64]$height.Value
    $display.Height.Valid = [bool]$height.Valid
    $display.Height.Error = $height.Error
    $display.Width.UsingDefault = (-not $display.Width.Present)
    $display.Height.UsingDefault = (-not $display.Height.Present)

    if ($display.Width.Valid -and $display.Height.Valid) {
        $supported = $false
        foreach ($resolution in $script:GdSupportedResolutions) {
            if ([uint64]$resolution.Width -eq $display.Width.Value -and [uint64]$resolution.Height -eq $display.Height.Value) {
                $supported = $true
                break
            }
        }
        if (-not $supported) {
            $pairText = "$($display.Width.Value) × $($display.Height.Value)"
            $display.Width.Valid = $false
            $display.Height.Valid = $false
            $display.Width.Error = "Resolution $pairText is not supported. Choose 1280×720, 1920×1080, 2560×1440 or 3840×2160."
            $display.Height.Error = $display.Width.Error
        }
    }

    $refresh = Gd-ParseUnsignedStrict -Text $display.Refresh.Raw -Maximum ([uint64]4294967295) -Name 'Refresh'
    if (-not $display.Refresh.Present -and -not $display.Refresh.Touched) {
        $refresh = [pscustomobject]@{ Valid = $true; Value = [uint64]60; Error = $null }
    } elseif ($refresh.Valid -and $refresh.Value -lt 60) {
        $refresh.Valid = $false
        $refresh.Error = 'Refresh must be at least 60 Hz'
    }
    $display.Refresh.Value = [uint64]$refresh.Value
    $display.Refresh.Valid = [bool]$refresh.Valid
    $display.Refresh.Error = $refresh.Error
    $display.Refresh.UsingDefault = (-not $display.Refresh.Present)

    foreach ($key in @('DisableLive2D', 'DisableSideCompositing', 'Diagnostics', 'NoteSmoothing')) {
        $field = $display.$key
        $parsed = Gd-ParseDisplayBool -Text $field.Raw -Name $key -Present $field.Present -Default ([bool]$field.Default)
        $field.Value = [bool]$parsed.Value
        $field.Valid = [bool]$parsed.Valid
        $field.Error = $parsed.Error
        $field.UsingDefault = (-not $field.Present)
    }

    $animation = Gd-ParseUnsignedStrict -Text $display.AnimationTiming.Raw -Maximum ([uint64]2) -Name 'AnimationTiming'
    if (-not $display.AnimationTiming.Present -and -not $display.AnimationTiming.Touched) {
        $animation = [pscustomobject]@{ Valid = $true; Value = [uint64]0; Error = $null }
    }
    $display.AnimationTiming.Value = [uint64]$animation.Value
    $display.AnimationTiming.Valid = [bool]$animation.Valid
    $display.AnimationTiming.Error = $animation.Error
    $display.AnimationTiming.UsingDefault = (-not $display.AnimationTiming.Present)
}

function Gd-UpdateRouteFields {
    param($Model, $Route)
    $enabled = Gd-ParseRoutingBool -Text $Route.Enabled.Raw -Name "$($Route.Key).Enabled" -Present $Route.Enabled.Present
    $Route.Enabled.Value = [bool]$enabled.Value
    $Route.Enabled.Valid = [bool]$enabled.Valid
    $Route.Enabled.Error = $enabled.Error

    $x = Gd-ParseSignedStrict -Text $Route.X.Raw -Minimum -65536 -Maximum 65536 -Name "$($Route.Key).X"
    if (-not $Route.X.Present -and -not $Route.X.Touched) { $x = [pscustomobject]@{ Valid = $true; Value = [int64]0; Error = $null } }
    $Route.X.Value = [int64]$x.Value
    $Route.X.Valid = [bool]$x.Valid
    $Route.X.Error = $x.Error

    $y = Gd-ParseSignedStrict -Text $Route.Y.Raw -Minimum -65536 -Maximum 65536 -Name "$($Route.Key).Y"
    if (-not $Route.Y.Present -and -not $Route.Y.Touched) { $y = [pscustomobject]@{ Valid = $true; Value = [int64]0; Error = $null } }
    $Route.Y.Value = [int64]$y.Value
    $Route.Y.Valid = [bool]$y.Valid
    $Route.Y.Error = $y.Error

    $width = Gd-ParseUnsignedStrict -Text $Route.Width.Raw -Maximum ([uint64]16384) -Name "$($Route.Key).Width"
    if (-not $Route.Width.Present -and -not $Route.Width.Touched) { $width = [pscustomobject]@{ Valid = $true; Value = [uint64]0; Error = $null } }
    $Route.Width.Value = [uint64]$width.Value
    $Route.Width.Valid = [bool]$width.Valid
    $Route.Width.Error = $width.Error

    $height = Gd-ParseUnsignedStrict -Text $Route.Height.Raw -Maximum ([uint64]16384) -Name "$($Route.Key).Height"
    if (-not $Route.Height.Present -and -not $Route.Height.Touched) { $height = [pscustomobject]@{ Valid = $true; Value = [uint64]0; Error = $null } }
    $Route.Height.Value = [uint64]$height.Value
    $Route.Height.Valid = [bool]$height.Valid
    $Route.Height.Error = $height.Error

    $fit = Gd-ParseFit -Text $Route.Fit.Raw -Present $Route.Fit.Present
    $Route.Fit.Value = [string]$fit.Value
    $Route.Fit.Valid = [bool]$fit.Valid
    $Route.Fit.Error = $fit.Error

    if ($Route.HasRenderLive2D) {
        $render = Gd-ParseRoutingBool -Text $Route.RenderLive2D.Raw -Name "$($Route.Key).RenderLive2D" -Present $Route.RenderLive2D.Present -Default $true
        $Route.RenderLive2D.Value = [bool]$render.Value
        $Route.RenderLive2D.Valid = [bool]$render.Valid
        $Route.RenderLive2D.Error = $render.Error
        $Route.RenderLive2D.UsingDefault = (-not $Route.RenderLive2D.Present)
    }

    $selectorKind = Gd-ClassifySelector $Route.Monitor.Raw
    $Route.Monitor.Value = $(if ($Route.Monitor.Present) { [string]$Route.Monitor.Raw } else { '' })
    $Route.Monitor.Valid = ($selectorKind -ne 'invalid')
    if (-not $Route.Monitor.Valid) {
        if ([string]::IsNullOrEmpty($Route.Monitor.Raw)) {
            $Route.Monitor.Error = 'Monitor is missing; choose a display or primary'
        } else {
            $Route.Monitor.Error = "Monitor must be primary, \\.\DISPLAYn, or a display interface path (found '$($Route.Monitor.Raw)')"
        }
    } else {
        $Route.Monitor.Error = $null
    }

    $pairValid = $true
    $pairError = $null
    if ($Route.Width.Valid -and $Route.Height.Valid) {
        if (($Route.Width.Value -eq 0) -ne ($Route.Height.Value -eq 0)) {
            $pairValid = $false
            $pairError = "$($Route.Key).Width and $($Route.Key).Height must both be zero (full monitor) or both be positive."
        }
    } else {
        $pairValid = $false
        $pairError = "$($Route.Key) Width/Height contain invalid values."
    }
    $Route.PairValid = $pairValid
    $Route.PairError = $pairError

    $Route.Mode = $(if ($Route.Width.Value -eq 0 -and $Route.Height.Value -eq 0) { 'full' } else { 'custom' })
}

function Gd-ParseRoutingMaster {
    param($Model)
    $master = Gd-ParseRoutingBool -Text $Model.Routing.Enabled.Raw -Name 'outputs.Enabled' -Present $Model.Routing.Enabled.Present
    $Model.Routing.Enabled.Value = [bool]$master.Value
    $Model.Routing.Enabled.Valid = [bool]$master.Valid
    $Model.Routing.Enabled.Error = $master.Error
    $missing = Gd-ParseMissingPolicy -Text $Model.Routing.MissingMonitor.Raw -Present $Model.Routing.MissingMonitor.Present
    $Model.Routing.MissingMonitor.Value = [string]$missing.Value
    $Model.Routing.MissingMonitor.Valid = [bool]$missing.Valid
    $Model.Routing.MissingMonitor.Error = $missing.Error
}

function Update-GdModel {
    param($Model, $Monitors = @())
    $Model.Validation = [pscustomobject]@{ Errors = @(); Warnings = @(); Notice = $null }
    Gd-ParseRoutingMaster -Model $Model
    Gd-UpdateDisplayFields -Model $Model
    $display = $Model.Display
    foreach ($key in $script:GdDisplayKeys) {
        $field = $display.$key
        if (-not $field.Valid) {
            $scope = 'Timing & diagnostics'
            if ($key -eq 'Width' -or $key -eq 'Height') { $scope = 'Output layout' }
            if ($key -eq 'DisableLive2D' -or $key -eq 'DisableSideCompositing') { $scope = 'Legacy presentation' }
            if ($Model.Routing.Enabled.Present -and $Model.Routing.Enabled.Valid -and $Model.Routing.Enabled.Value -and ($key -eq 'DisableLive2D' -or $key -eq 'DisableSideCompositing')) {
                Gd-AddValidationMessage -Model $Model -Severity 'Warning' -Scope $scope -Message ("$key is a legacy presentation setting and is ignored while output routing is enabled; the saved value is preserved. " + $field.Error) -ControlKey ("display." + $key)
            } else {
                Gd-AddValidationMessage -Model $Model -Severity 'Error' -Scope $scope -Message $field.Error -ControlKey ("display." + $key)
            }
        }
    }
    if ($Model.EncodingWarning) {
        Gd-AddValidationMessage -Model $Model -Severity 'Warning' -Scope 'File' -Message $Model.EncodingWarning -ControlKey 'file.encoding'
    }

    $routing = $Model.Routing
    if (-not $routing.Enabled.Valid) {
        Gd-AddValidationMessage -Model $Model -Severity 'Error' -Scope 'Routing' -Message $routing.Enabled.Error -ControlKey 'routing.enabled'
    }
    $masterOn = ($routing.Enabled.Valid -and $routing.Enabled.Value)

    if ($masterOn -and -not $routing.MissingMonitor.Valid) {
        Gd-AddValidationMessage -Model $Model -Severity 'Error' -Scope 'Routing' -Message $routing.MissingMonitor.Error -ControlKey 'routing.missing'
    } elseif (-not $masterOn -and -not $routing.MissingMonitor.Valid) {
        Gd-AddValidationMessage -Model $Model -Severity 'Warning' -Scope 'Routing' -Message ("$($routing.MissingMonitor.Error) This value is ignored while output routing is off.") -ControlKey 'routing.missing'
    }

    $enabledCount = 0
    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $routing.Routes[$definition.Key]
        Gd-UpdateRouteFields -Model $Model -Route $route
        $active = ($masterOn -and $route.Enabled.Valid -and $route.Enabled.Value)
        if ($active) { $enabledCount++ }

        $routeIssues = @()
        if (-not $route.Enabled.Valid) {
            $routeIssues += [pscustomobject]@{ Field = 'Enabled'; Message = $route.Enabled.Error }
        }
        if ($active) {
            if ([string]::IsNullOrEmpty($route.Monitor.Value)) {
                $routeIssues += [pscustomobject]@{ Field = 'Monitor'; Message = "$($definition.Key).Monitor is required when this output is enabled." }
            } elseif (-not $route.Monitor.Valid) {
                $routeIssues += [pscustomobject]@{ Field = 'Monitor'; Message = $route.Monitor.Error }
            }
            foreach ($name in @('X', 'Y', 'Width', 'Height')) {
                $field = $route.$name
                if (-not $field.Valid) { $routeIssues += [pscustomobject]@{ Field = $name; Message = $field.Error } }
            }
            if ($route.Width.Valid -and $route.Height.Valid -and -not $route.PairValid) {
                $routeIssues += [pscustomobject]@{ Field = 'Size'; Message = $route.PairError }
            }
            if (-not $route.Fit.Valid) {
                $routeIssues += [pscustomobject]@{ Field = 'Fit'; Message = $route.Fit.Error }
            }
            if ($route.HasRenderLive2D -and -not $route.RenderLive2D.Valid) {
                $routeIssues += [pscustomobject]@{ Field = 'RenderLive2D'; Message = $route.RenderLive2D.Error }
            }
        } else {
            # Inert values stay editable, but a value the user just changed must
            # not silently become a broken saved setting.
            if (-not $route.Enabled.Valid -and $route.Enabled.Touched) {
                $routeIssues += [pscustomobject]@{ Field = 'Enabled'; Message = $route.Enabled.Error }
            }
            foreach ($name in @('Monitor', 'X', 'Y', 'Width', 'Height', 'Fit')) {
                $field = $route.$name
                if (-not $field.Valid -and $field.Touched) {
                    $routeIssues += [pscustomobject]@{ Field = $name; Message = $field.Error }
                }
            }
            if ($route.HasRenderLive2D -and -not $route.RenderLive2D.Valid -and $route.RenderLive2D.Touched) {
                $routeIssues += [pscustomobject]@{ Field = 'RenderLive2D'; Message = $route.RenderLive2D.Error }
            }
            if (-not $route.PairValid -and ($route.Width.Touched -or $route.Height.Touched)) {
                $routeIssues += [pscustomobject]@{ Field = 'Size'; Message = $route.PairError }
            }
        }
        foreach ($issue in $routeIssues) {
            $message = "$($definition.Label): $($issue.Message)"
            if ($active -or $issue.Field -eq 'Enabled') {
                Gd-AddValidationMessage -Model $Model -Severity 'Error' -Scope 'Routing' -Message $message -ControlKey ("route." + $definition.Key + "." + $issue.Field) -Role $definition.Key
            } else {
                Gd-AddValidationMessage -Model $Model -Severity 'Warning' -Scope 'Routing' -Message ($message + ' This output is off, so the value is ignored.') -ControlKey ("route." + $definition.Key + "." + $issue.Field) -Role $definition.Key
            }
        }

        if ($masterOn -and -not $route.Enabled.Value) {
            continue
        }
        if ($masterOn -and $route.Enabled.Value -and [string]::IsNullOrEmpty($route.Monitor.Value)) {
            continue
        }
    }

    if ($masterOn -and $enabledCount -eq 0) {
        $Model.Validation.Notice = 'alloff'
    } elseif ($masterOn -and $routing.Routes['main'].Enabled.Value -eq $false) {
        $Model.Validation.Notice = 'mainoff'
    }

    # Contextual monitor/destination warnings are filled by Resolve-GdRoutes.
    $view = Resolve-GdRoutes -Model $Model -Monitors $Monitors
    $Model.View = $view
    foreach ($warning in $view.Warnings) {
        Gd-AddValidationMessage -Model $Model -Severity 'Warning' -Scope 'Routing' -Message $warning.Message -ControlKey $warning.ControlKey -Role $warning.Role
    }
    if ($view.Warnings.Count -gt 0 -and $masterOn) {
        foreach ($route in $view.Routes) {
            if ($route.Issue -eq 'MissingMonitor' -or $route.Issue -eq 'PrimaryFallback' -or $route.Issue -eq 'DestinationOverflow') {
                # already represented in view.Warnings
            }
        }
    }
    return $Model
}

# ---------------------------------------------------------------------------
# Monitor matching, placement and preview (mirrors routing_monitor.cpp)
# ---------------------------------------------------------------------------

function Gd-GetPrimaryMonitor {
    param($Monitors)
    foreach ($monitor in @($Monitors)) {
        if ($monitor.Primary) { return $monitor }
    }
    if (@($Monitors).Count -gt 0) { return @($Monitors)[0] }
    return $null
}

function Gd-FindMonitor {
    param([string]$Selector, $Monitors)
    $kind = Gd-ClassifySelector $Selector
    if ($kind -eq 'invalid') { return [pscustomobject]@{ Kind = $kind; Monitor = $null } }
    if ($kind -eq 'primary') { return [pscustomobject]@{ Kind = $kind; Monitor = (Gd-GetPrimaryMonitor $Monitors) } }
    foreach ($monitor in @($Monitors)) {
        if ($kind -eq 'device' -and $monitor.Device -ieq $Selector) {
            return [pscustomobject]@{ Kind = $kind; Monitor = $monitor }
        }
        if ($kind -eq 'target' -and -not [string]::IsNullOrEmpty($monitor.Target) -and $monitor.Target -ieq $Selector) {
            return [pscustomobject]@{ Kind = $kind; Monitor = $monitor }
        }
    }
    return [pscustomobject]@{ Kind = $kind; Monitor = $null }
}

function Gd-GetContentRect {
    param([uint64]$DestWidth, [uint64]$DestHeight, [uint64]$SourceWidth, [uint64]$SourceHeight, [bool]$Stretch)
    if ($DestWidth -eq 0 -or $DestHeight -eq 0) {
        return [pscustomobject]@{ Left = [int64]0; Top = [int64]0; Right = [int64]0; Bottom = [int64]0 }
    }
    if ($Stretch -or $SourceWidth -eq 0 -or $SourceHeight -eq 0) {
        return [pscustomobject]@{ Left = [int64]0; Top = [int64]0; Right = [int64]$DestWidth; Bottom = [int64]$DestHeight }
    }
    $width = [uint64]0
    $height = [uint64]0
    if ($DestWidth * $SourceHeight -le $DestHeight * $SourceWidth) {
        $width = $DestWidth
        $height = [uint64][System.Math]::Floor(($SourceHeight * $DestWidth * 2 + $SourceWidth) / (2 * $SourceWidth))
    } else {
        $height = $DestHeight
        $width = [uint64][System.Math]::Floor(($SourceWidth * $DestHeight * 2 + $SourceHeight) / (2 * $SourceHeight))
    }
    if ($width -eq 0) { $width = 1 }
    if ($height -eq 0) { $height = 1 }
    if ($width -gt $DestWidth) { $width = $DestWidth }
    if ($height -gt $DestHeight) { $height = $DestHeight }
    $left = [int64](($DestWidth - $width) / 2)
    $top = [int64](($DestHeight - $height) / 2)
    return [pscustomobject]@{ Left = $left; Top = $top; Right = ($left + [int64]$width); Bottom = ($top + [int64]$height) }
}

function Resolve-GdRoutes {
    param($Model, $Monitors = @())
    $view = [pscustomobject]@{
        MasterEnabled = $false
        Primary = $null
        Routes = @()
        Warnings = @()
        EnabledCount = 0
        RoutedCount = 0
    }
    $master = ($Model.Routing.Enabled.Valid -and $Model.Routing.Enabled.Value)
    $view.MasterEnabled = $master
    $view.Primary = Gd-GetPrimaryMonitor -Monitors $Monitors
    if (-not $master) { return $view }

    $missingPolicy = $Model.Routing.MissingMonitor.Value
    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $Model.Routing.Routes[$definition.Key]
        $entry = [pscustomobject]@{
            Key = $definition.Key
            Label = $definition.Label
            Color = $definition.Color
            Enabled = [bool]($route.Enabled.Valid -and $route.Enabled.Value)
            Selector = $route.Monitor.Value
            Monitor = $null
            Destination = $null
            Content = $null
            Issue = 'None'
            IssueText = $null
            Routed = $false
            SourceWidth = [uint64]$definition.SourceWidth
            SourceHeight = [uint64]$definition.SourceHeight
        }
        if (-not $entry.Enabled) {
            $view.Routes += $entry
            continue
        }
        if (-not $route.Monitor.Valid -or [string]::IsNullOrEmpty($route.Monitor.Value)) {
            $entry.Issue = 'SelectorInvalid'
            $entry.IssueText = "$($definition.Label): the saved monitor selector is invalid"
            $view.Warnings += [pscustomobject]@{ Role = $definition.Key; ControlKey = ("route." + $definition.Key + '.Monitor'); Message = $entry.IssueText }
            $view.Routes += $entry
            continue
        }
        $match = Gd-FindMonitor -Selector $route.Monitor.Value -Monitors $Monitors
        $monitor = $match.Monitor
        if ($null -eq $monitor) {
            if ($match.Kind -ne 'invalid' -and $missingPolicy -eq 'primary' -and $null -ne $view.Primary) {
                $monitor = $view.Primary
                $entry.Issue = 'PrimaryFallback'
                $entry.IssueText = "$($definition.Label): saved monitor $($route.Monitor.Value) is unavailable; MissingMonitor=primary will use $($monitor.Device) at runtime."
            } else {
                $entry.Issue = 'MonitorMissing'
                $entry.IssueText = "$($definition.Label): saved monitor $($route.Monitor.Value) is unavailable; this output will stay off."
            }
            $view.Warnings += [pscustomobject]@{ Role = $definition.Key; ControlKey = ("route." + $definition.Key + '.Monitor'); Message = $entry.IssueText }
        }
        if ($null -ne $monitor) {
            $entry.Monitor = $monitor
            $monitorWidth = [int64]$monitor.Width
            $monitorHeight = [int64]$monitor.Height
            $width = $(if ($route.Width.Value -ne 0) { [int64]$route.Width.Value } else { $monitorWidth })
            $height = $(if ($route.Height.Value -ne 0) { [int64]$route.Height.Value } else { $monitorHeight })
            $left = [int64]$monitor.Left + [int64]$route.X.Value
            $top = [int64]$monitor.Top + [int64]$route.Y.Value
            $limit = [int64]2147483647
            $valid = ($width -gt 0 -and $height -gt 0 -and $width -le 16384 -and $height -le 16384 -and
                      $left -ge (-1 * $limit) -and $left -le $limit -and $top -ge (-1 * $limit) -and $top -le $limit -and
                      ($left + $width) -le $limit -and ($top + $height) -le $limit)
            if (-not $valid) {
                $entry.Issue = 'DestinationOverflow'
                $entry.IssueText = "$($definition.Label): the destination rectangle is not representable and will stay off."
                $view.Warnings += [pscustomobject]@{ Role = $definition.Key; ControlKey = ("route." + $definition.Key + '.Size'); Message = $entry.IssueText }
            } else {
                $entry.Destination = [pscustomobject]@{
                    Left = $left; Top = $top; Right = ($left + $width); Bottom = ($top + $height)
                    Width = $width; Height = $height
                }
                $entry.Content = Gd-GetContentRect -DestWidth ([uint64]$width) -DestHeight ([uint64]$height) -SourceWidth $entry.SourceWidth -SourceHeight $entry.SourceHeight -Stretch ($route.Fit.Value -eq 'stretch')
                $entry.Routed = $true
                $view.RoutedCount++
            }
        }
        $view.Routes += $entry
    }
    $view.EnabledCount = @($view.Routes | Where-Object { $_.Enabled }).Count
    # Cloned monitors share one desktop surface; warn about the later route.
    for ($first = 0; $first -lt $view.Routes.Count; $first++) {
        $a = $view.Routes[$first]
        if (-not $a.Routed) { continue }
        for ($second = $first + 1; $second -lt $view.Routes.Count; $second++) {
            $b = $view.Routes[$second]
            if (-not $b.Routed) { continue }
            if ($a.Monitor.Device -ieq $b.Monitor.Device) { continue }
            if ($a.Monitor.Left -eq $b.Monitor.Left -and $a.Monitor.Top -eq $b.Monitor.Top -and
                $a.Monitor.Right -eq $b.Monitor.Right -and $a.Monitor.Bottom -eq $b.Monitor.Bottom) {
                $b.Issue = 'CloneSharedDesktop'
                $b.IssueText = "$($b.Label): this display shares a desktop with $($a.Label); cloned monitors show one surface."
                $view.Warnings += [pscustomobject]@{ Role = $b.Key; ControlKey = ("route." + $b.Key + '.Monitor'); Message = $b.IssueText }
            }
        }
    }
    return $view
}

function Get-GdPreviewLayout {
    param($Monitors = @(), $Routes = @(), [int]$Width = 900, [int]$Height = 260, [int]$Padding = 16)
    $monitorList = @($Monitors)
    $routeList = @($Routes)
    if ($monitorList.Count -eq 0 -and $routeList.Count -eq 0) {
        return [pscustomobject]@{ Scale = 1.0; Union = $null; Monitors = @(); Routes = @(); Empty = $true; Width = $Width; Height = $Height }
    }
    $left = [int64]0; $top = [int64]0; $right = [int64]0; $bottom = [int64]0; $have = $false
    foreach ($monitor in $monitorList) {
        if (-not $have) { $left = $monitor.Left; $top = $monitor.Top; $right = $monitor.Right; $bottom = $monitor.Bottom; $have = $true }
        else {
            if ($monitor.Left -lt $left) { $left = $monitor.Left }
            if ($monitor.Top -lt $top) { $top = $monitor.Top }
            if ($monitor.Right -gt $right) { $right = $monitor.Right }
            if ($monitor.Bottom -gt $bottom) { $bottom = $monitor.Bottom }
        }
    }
    foreach ($route in $routeList) {
        if (-not $route.Routed -or $null -eq $route.Destination) { continue }
        $d = $route.Destination
        if (-not $have) { $left = $d.Left; $top = $d.Top; $right = $d.Right; $bottom = $d.Bottom; $have = $true }
        else {
            if ($d.Left -lt $left) { $left = $d.Left }
            if ($d.Top -lt $top) { $top = $d.Top }
            if ($d.Right -gt $right) { $right = $d.Right }
            if ($d.Bottom -gt $bottom) { $bottom = $d.Bottom }
        }
    }
    if (-not $have) {
        return [pscustomobject]@{ Scale = 1.0; Union = $null; Monitors = @(); Routes = @(); Empty = $true; Width = $Width; Height = $Height }
    }
    $unionWidth = [double]($right - $left)
    $unionHeight = [double]($bottom - $top)
    if ($unionWidth -lt 1) { $unionWidth = 1 }
    if ($unionHeight -lt 1) { $unionHeight = 1 }
    $availableWidth = [double][System.Math]::Max(1, $Width - 2 * $Padding)
    $availableHeight = [double][System.Math]::Max(1, $Height - 2 * $Padding)
    $scale = [System.Math]::Min($availableWidth / $unionWidth, $availableHeight / $unionHeight)
    if ($scale -le 0) { $scale = 0.001 }
    $offsetX = ($Width - $unionWidth * $scale) / 2.0 - $left * $scale
    $offsetY = ($Height - $unionHeight * $scale) / 2.0 - $top * $scale
    $monitorViews = @()
    foreach ($monitor in $monitorList) {
        $monitorViews += [pscustomobject]@{
            Monitor = $monitor
            X = $offsetX + $monitor.Left * $scale
            Y = $offsetY + $monitor.Top * $scale
            W = $monitor.Width * $scale
            H = $monitor.Height * $scale
            Label = $monitor.Label
            Primary = [bool]$monitor.Primary
        }
    }
    $routeViews = @()
    foreach ($route in $routeList) {
        if (-not $route.Routed -or $null -eq $route.Destination) { continue }
        $d = $route.Destination
        $routeViews += [pscustomobject]@{
            Key = $route.Key; Label = $route.Label; Color = $route.Color
            X = $offsetX + $d.Left * $scale
            Y = $offsetY + $d.Top * $scale
            W = $d.Width * $scale
            H = $d.Height * $scale
            Destination = $d
            Content = $route.Content
            Monitor = $route.Monitor
        }
    }
    return [pscustomobject]@{
        Scale = $scale
        Union = [pscustomobject]@{ Left = $left; Top = $top; Right = $right; Bottom = $bottom; Width = ($right - $left); Height = ($bottom - $top) }
        Monitors = $monitorViews
        Routes = $routeViews
        Empty = $false
        Width = $Width
        Height = $Height
    }
}

# ---------------------------------------------------------------------------
# Monitor selector choices
# ---------------------------------------------------------------------------

function Gd-MonitorDisplayNumber {
    param($Monitor)
    if ($Monitor.Device -match 'DISPLAY(\d+)$') { return [int]$Matches[1] }
    return 0
}

function Gd-MonitorFriendlyLabel {
    param($Monitor, [string]$Suffix = '')
    $number = Gd-MonitorDisplayNumber $Monitor
    $name = $Monitor.Name
    if ([string]::IsNullOrEmpty($name)) { $name = $Monitor.AdapterName }
    if ([string]::IsNullOrEmpty($name)) { $name = 'Display' }
    $primary = $(if ($Monitor.Primary) { ' — Primary' } else { '' })
    $text = "Display $number ($($Monitor.Width) × $($Monitor.Height)) — $name$primary"
    if (-not [string]::IsNullOrEmpty($Suffix)) { $text += " $Suffix" }
    return $text
}

function Get-GdMonitorChoices {
    param($Monitors = @(), [AllowNull()][string]$SavedSelector, [bool]$AllowEmpty = $false)
    $monitorList = @($Monitors)
    $saved = $(if ($null -eq $SavedSelector) { '' } else { [string]$SavedSelector })
    $items = @()
    $selectedValue = $null
    if ($AllowEmpty -and [string]::IsNullOrEmpty($saved)) {
        $items += [pscustomobject]@{ Value = ''; Label = 'No monitor selected'; Kind = 'empty'; Available = $true; Monitor = $null }
        $selectedValue = ''
    }
    $items += [pscustomobject]@{ Value = 'primary'; Label = 'Primary display (automatic)'; Kind = 'primary'; Available = $true; Monitor = (Gd-GetPrimaryMonitor $monitorList) }
    if ($saved -ieq 'primary') { $selectedValue = 'primary' }

    foreach ($monitor in $monitorList) {
        $value = $null
        if (-not [string]::IsNullOrEmpty($saved) -and ($monitor.Device -ieq $saved -or (-not [string]::IsNullOrEmpty($monitor.Target) -and $monitor.Target -ieq $saved))) {
            $value = $saved
        } elseif (-not [string]::IsNullOrEmpty($monitor.Target)) {
            $value = $monitor.Target
        } else {
            $value = $monitor.Device
        }
        $suffix = ''
        if ($value -ieq $monitor.Device) { $suffix = "(device name $($monitor.Device))" }
        $item = [pscustomobject]@{
            Value = $value
            Label = (Gd-MonitorFriendlyLabel -Monitor $monitor -Suffix $suffix)
            Kind = 'monitor'
            Available = $true
            Monitor = $monitor
        }
        $items += $item
        if (-not [string]::IsNullOrEmpty($saved) -and $value -ieq $saved) { $selectedValue = $value }
    }

    if (-not [string]::IsNullOrEmpty($saved) -and $saved -ine 'primary') {
        $matched = $false
        foreach ($item in $items) {
            if ($item.Value -ieq $saved) { $matched = $true; break }
        }
        if (-not $matched) {
            $kind = Gd-ClassifySelector $saved
            $label = $(if ($kind -eq 'invalid') { "Invalid saved selector: $saved (choose a display)" } else { "UNAVAILABLE: $saved (saved but not connected)" })
            $items += [pscustomobject]@{ Value = $saved; Label = $label; Kind = $(if ($kind -eq 'invalid') { 'invalid' } else { 'unavailable' }); Available = $false; Monitor = $null }
            $selectedValue = $saved
        }
    }
    if ($null -eq $selectedValue) {
        if ($items.Count -gt 0) { $selectedValue = $items[0].Value }
    }
    return [pscustomobject]@{ Items = $items; Selected = $selectedValue }
}

# ---------------------------------------------------------------------------
# Save planning and serialization
# ---------------------------------------------------------------------------

function Gd-FieldShouldWrite {
    param($Field, [bool]$Force = $false)
    if ($Force) { return $true }
    if ($Field.Present) { return $true }
    if ($Field.Touched) { return $true }
    if ($Field.Kind -eq 'bool' -or $Field.Kind -eq 'display-bool') {
        return ([bool]$Field.Value -ne [bool]$Field.Default)
    }
    if ($Field.Kind -eq 'selector' -or $Field.Kind -eq 'missing' -or $Field.Kind -eq 'fit') {
        return (-not [string]::Equals([string]$Field.Value, [string]$Field.Default, [System.StringComparison]::OrdinalIgnoreCase))
    }
    return ($Field.Value -ne $Field.Default)
}

function Gd-FieldPlanValue {
    param($Field, [bool]$Force = $false)
    $write = Gd-FieldShouldWrite -Field $Field -Force $Force
    if (-not $write) { return [pscustomobject]@{ Write = $false; Value = $null } }
    $value = $null
    if ($Field.Present -and -not $Field.Touched) {
        $value = $Field.Raw
    } else {
        switch ($Field.Kind) {
            'bool' { $value = $(if ($Field.Value) { '1' } else { '0' }) }
            'display-bool' { $value = $(if ($Field.Value) { '1' } else { '0' }) }
            'fit' { $value = [string]$Field.Value }
            'missing' { $value = [string]$Field.Value }
            'selector' { $value = [string]$Field.Value }
            default { $value = Gd-FormatInvariant $Field.Value }
        }
    }
    return [pscustomobject]@{ Write = $true; Value = [string]$value }
}

function Get-GdSavePlan {
    param($Model)
    $plan = [pscustomobject]@{
        Sections = [ordered]@{}
        Warnings = @()
    }
    foreach ($name in @('display', 'outputs', 'output.main', 'output.left', 'output.right', 'output.touch')) {
        $plan.Sections[$name] = [ordered]@{}
    }
    $display = $Model.Display
    foreach ($key in $script:GdDisplayKeys) {
        $field = $display.$key
        $decision = Gd-FieldPlanValue -Field $field
        if ($decision.Write) {
            $plan.Sections['display'][$key] = $decision.Value
        }
    }

    $routing = $Model.Routing
    $masterOn = ($routing.Enabled.Valid -and $routing.Enabled.Value)
    $enabledDecision = Gd-FieldPlanValue -Field $routing.Enabled
    if ($enabledDecision.Write) { $plan.Sections['outputs']['Enabled'] = $enabledDecision.Value }
    $missingDecision = Gd-FieldPlanValue -Field $routing.MissingMonitor
    if ($missingDecision.Write) { $plan.Sections['outputs']['MissingMonitor'] = $missingDecision.Value }

    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $routing.Routes[$definition.Key]
        $section = $plan.Sections[$definition.Section]
        $routeActive = ($masterOn -and $route.Enabled.Valid -and $route.Enabled.Value)
        $enabledWrite = Gd-FieldPlanValue -Field $route.Enabled -Force ($route.SectionPresent -or $route.Enabled.Value)
        if ($enabledWrite.Write) { $section['Enabled'] = $enabledWrite.Value }
        $monitorWrite = Gd-FieldPlanValue -Field $route.Monitor -Force ($routeActive -and -not [string]::IsNullOrEmpty($route.Monitor.Value))
        if ($monitorWrite.Write) { $section['Monitor'] = $monitorWrite.Value }
        foreach ($name in @('X', 'Y', 'Width', 'Height')) {
            $decision = Gd-FieldPlanValue -Field $route.$name
            if ($decision.Write) { $section[$name] = $decision.Value }
        }
        $fitDecision = Gd-FieldPlanValue -Field $route.Fit
        if ($fitDecision.Write) { $section['Fit'] = $fitDecision.Value }
        if ($route.HasRenderLive2D) {
            $renderDecision = Gd-FieldPlanValue -Field $route.RenderLive2D
            if ($renderDecision.Write) { $section['RenderLive2D'] = $renderDecision.Value }
        }
    }
    return $plan
}

function Gd-ParseLineKey {
    param([string]$Line)
    $trimmed = Gd-Trim $Line
    if ($trimmed.Length -eq 0) { return $null }
    if ($trimmed[0] -eq ';') { return $null }
    $equals = $trimmed.IndexOf('=')
    if ($equals -le 0) { return $null }
    return [pscustomobject]@{
        Key = (Gd-Trim ($trimmed.Substring(0, $equals))).ToLowerInvariant()
        Value = (Gd-Trim ($trimmed.Substring($equals + 1)))
    }
}

function Gd-GetSectionCanonicalNames {
    param([string]$Lower)
    switch ($Lower) {
        'display' { return @('Width', 'Height', 'Refresh', 'DisableLive2D', 'DisableSideCompositing', 'AnimationTiming', 'Diagnostics', 'NoteSmoothing') }
        'outputs' { return @('Enabled', 'MissingMonitor') }
        'output.main' { return @('Enabled', 'Monitor', 'X', 'Y', 'Width', 'Height', 'Fit') }
        'output.left' { return @('Enabled', 'Monitor', 'X', 'Y', 'Width', 'Height', 'Fit', 'RenderLive2D') }
        'output.right' { return @('Enabled', 'Monitor', 'X', 'Y', 'Width', 'Height', 'Fit', 'RenderLive2D') }
        'output.touch' { return @('Enabled', 'Monitor', 'X', 'Y', 'Width', 'Height', 'Fit') }
    }
    return @()
}

function Gd-IsManagedSection {
    param([string]$Lower)
    return ($null -ne (Gd-GetSectionCanonicalNames $Lower) -and @(Gd-GetSectionCanonicalNames $Lower).Count -gt 0)
}

function ConvertTo-GdIniText {
    param($Model, $Plan)
    $lines = @($Model.Lines)
    $occurrences = @(Gd-GetSectionOccurrences -Lines $lines)
    $newline = $Model.Newline
    if ([string]::IsNullOrEmpty($newline)) { $newline = "`r`n" }

    # Build lookup: lower section name -> ordered occurrence list.
    $bySection = @{}
    foreach ($section in $occurrences) {
        if (-not $bySection.ContainsKey($section.Lower)) { $bySection[$section.Lower] = @() }
        $bySection[$section.Lower] += $section
    }

    $output = @()
    $emittedManaged = @{}
    $index = 0
    while ($index -lt $lines.Count) {
        $line = $lines[$index]
        $trimmed = Gd-Trim $line
        $isHeader = ($trimmed.Length -ge 2 -and $trimmed[0] -eq '[' -and $trimmed[$trimmed.Length - 1] -eq ']')
        if (-not $isHeader) {
            $output += $line
            $index++
            continue
        }
        $name = Gd-Trim ($trimmed.Substring(1, $trimmed.Length - 2))
        $lower = $name.ToLowerInvariant()
        $section = $null
        foreach ($candidate in $occurrences) {
            if ($candidate.HeaderIndex -eq $index) { $section = $candidate; break }
        }
        if ($null -eq $section) { $output += $line; $index++; continue }

        if (-not (Gd-IsManagedSection $lower)) {
            $output += $line
            $index++
            while ($index -lt $lines.Count) {
                $candidateTrim = Gd-Trim $lines[$index]
                if ($candidateTrim.Length -ge 2 -and $candidateTrim[0] -eq '[' -and $candidateTrim[$candidateTrim.Length - 1] -eq ']') { break }
                $output += $lines[$index]
                $index++
            }
            continue
        }

        if ($emittedManaged.ContainsKey($lower)) {
            # Drop the duplicate header and body; its comments were merged into
            # the first occurrence below.
            $index++
            while ($index -lt $lines.Count) {
                $candidateTrim = Gd-Trim $lines[$index]
                if ($candidateTrim.Length -ge 2 -and $candidateTrim[0] -eq '[' -and $candidateTrim[$candidateTrim.Length - 1] -eq ']') { break }
                $index++
            }
            continue
        }
        $emittedManaged[$lower] = $true
        $output += "[$lower]"
        $canonicalKeys = @(Gd-GetSectionCanonicalNames $lower)
        $emittedKeys = @{}
        $mergedBody = @()
        $occurrenceList = @($bySection[$lower])
        if ($occurrenceList.Count -gt 0) {
            $mergedBody += @($occurrenceList[0].Body)
            # Later duplicate sections are ignored by the Windows profile API.
            # Do not move any of their keys into the active section: that would
            # activate a value the runtime never saw. Keep their complete body
            # as clearly marked comments so the user can recover it manually.
            for ($dupIndex = 1; $dupIndex -lt $occurrenceList.Count; $dupIndex++) {
                $mergedBody += ''
                $mergedBody += "; Duplicate section [$lower] was ignored by the Windows profile API and is kept as comments."
                foreach ($dupLine in @($occurrenceList[$dupIndex].Body)) {
                    $dupTrim = Gd-Trim $dupLine
                    if ($dupTrim.Length -eq 0) {
                        $mergedBody += ';'
                    } elseif ($dupTrim[0] -eq ';') {
                        $mergedBody += $dupLine
                    } else {
                        $mergedBody += ('; ' + $dupLine)
                    }
                }
            }
        }
        foreach ($bodyLine in $mergedBody) {
            $bodyTrim = Gd-Trim $bodyLine
            if ($bodyTrim.Length -ge 2 -and $bodyTrim[0] -eq '[' -and $bodyTrim[$bodyTrim.Length - 1] -eq ']') { continue }
            $parsed = Gd-ParseLineKey $bodyLine
            if ($null -eq $parsed) {
                $output += $bodyLine
                continue
            }
            $keyLower = $parsed.Key
            $canonical = $null
            foreach ($candidate in $canonicalKeys) {
                if ($candidate.ToLowerInvariant() -eq $keyLower) { $canonical = $candidate; break }
            }
            if ($null -eq $canonical) {
                $output += $bodyLine
                continue
            }
            if ($emittedKeys.ContainsKey($keyLower)) { continue }
            $emittedKeys[$keyLower] = $true
            if ($Plan.Sections[$lower].Contains($canonical)) {
                $output += ($canonical + '=' + [string]$Plan.Sections[$lower][$canonical])
            } else {
                $output += ($canonical + '=' + [string]$parsed.Value)
            }
        }
        foreach ($canonical in $canonicalKeys) {
            $keyLower = $canonical.ToLowerInvariant()
            if ($emittedKeys.ContainsKey($keyLower)) { continue }
            if ($Plan.Sections[$lower].Contains($canonical)) {
                $output += ($canonical + '=' + [string]$Plan.Sections[$lower][$canonical])
                $emittedKeys[$keyLower] = $true
            }
        }
        # Skip the original body lines; they were emitted from mergedBody above.
        $index++
        while ($index -lt $lines.Count) {
            $candidateTrim = Gd-Trim $lines[$index]
            if ($candidateTrim.Length -ge 2 -and $candidateTrim[0] -eq '[' -and $candidateTrim[$candidateTrim.Length - 1] -eq ']') { break }
            $index++
        }
    }

    # Append managed sections that do not exist yet.
    foreach ($lower in @('display', 'outputs', 'output.main', 'output.left', 'output.right', 'output.touch')) {
        if ($emittedManaged.ContainsKey($lower)) { continue }
        $values = $Plan.Sections[$lower]
        if ($values.Count -eq 0) { continue }
        if ($output.Count -gt 0 -and $output[$output.Count - 1] -ne '') { $output += '' }
        $output += "[$lower]"
        foreach ($canonical in @(Gd-GetSectionCanonicalNames $lower)) {
            if ($values.Contains($canonical)) {
                $output += ($canonical + '=' + [string]$values[$canonical])
            }
        }
        $emittedManaged[$lower] = $true
    }

    $text = ($output -join $newline)
    if ($Model.FinalNewline -or -not $Model.Exists) {
        if (-not $text.EndsWith($newline)) { $text += $newline }
    }
    return $text
}

# ---------------------------------------------------------------------------
# File fingerprint, save and backup
# ---------------------------------------------------------------------------

function Get-GdFileFingerprint {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return [pscustomobject]@{ Exists = $false; Length = 0; LastWriteUtc = $null; Hash = $null }
    }
    $item = Get-Item -LiteralPath $Path
    $hash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
    return [pscustomobject]@{
        Exists = $true
        Length = [int64]$item.Length
        LastWriteUtc = $item.LastWriteTimeUtc
        Hash = $hash
    }
}

function Test-GdFileChanged {
    param($Fingerprint, [string]$Path)
    $current = Get-GdFileFingerprint -Path $Path
    if ($null -eq $Fingerprint) { return ($current.Exists) }
    if ([bool]$Fingerprint.Exists -ne [bool]$current.Exists) { return $true }
    if (-not $current.Exists) { return $false }
    if ([string]$Fingerprint.Hash -ne [string]$current.Hash) { return $true }
    return $false
}

function Gd-NewBackupPath {
    param([string]$Path)
    $stamp = (Get-Date).ToString('yyyyMMdd-HHmmss-fff', $script:GdInvariant)
    $candidate = "$Path.bak-$stamp"
    $suffix = 1
    while (Test-Path -LiteralPath $candidate) {
        $candidate = "$Path.bak-$stamp-$suffix"
        $suffix++
    }
    return $candidate
}

function Save-GdConfig {
    param(
        $Model,
        [string]$Path,
        [bool]$CreateBackup = $true,
        $ExpectedFingerprint = $null,
        [switch]$AllowInvalid
    )
    if ($null -eq $Path -or $Path.Length -eq 0) { throw 'No target INI path was supplied.' }
    $directory = [System.IO.Path]::GetDirectoryName($Path)
    if ([string]::IsNullOrEmpty($directory)) { $directory = (Get-Location).Path }
    if (-not (Test-Path -LiteralPath $directory -PathType Container)) {
        throw "The target folder does not exist: $directory"
    }
    $null = Update-GdModel -Model $Model -Monitors @()
    if ($Model.Validation.Errors.Count -gt 0 -and -not $AllowInvalid) {
        $messages = @($Model.Validation.Errors | ForEach-Object { $_.Message })
        throw ("The configuration has validation errors and was not written:`r`n- " + ($messages -join "`r`n- "))
    }
    if ($null -ne $ExpectedFingerprint -and (Test-GdFileChanged -Fingerprint $ExpectedFingerprint -Path $Path)) {
        $errorRecord = New-Object System.Exception("The INI changed on disk since it was loaded. Reload it before saving, or save again to overwrite explicitly.")
        $errorRecord.Data['GdConflict'] = $true
        throw $errorRecord
    }
    $plan = Get-GdSavePlan -Model $Model
    $text = ConvertTo-GdIniText -Model $Model -Plan $plan
    $encoded = Gd-EncodeIniText -Text $text -PreferredEncoding $Model.Encoding
    # Check again immediately before replacing: the file may have appeared or
    # changed while the plan was being built.
    if ($null -ne $ExpectedFingerprint -and (Test-GdFileChanged -Fingerprint $ExpectedFingerprint -Path $Path)) {
        $errorRecord = New-Object System.Exception("The INI changed on disk while saving. The target was not overwritten.")
        $errorRecord.Data['GdConflict'] = $true
        throw $errorRecord
    }
    $temp = Join-Path $directory ('.' + [System.IO.Path]::GetFileName($Path) + '.tmp-' + [System.Guid]::NewGuid().ToString('N'))
    $backup = $null
    $targetExists = Test-Path -LiteralPath $Path -PathType Leaf
    try {
        [System.IO.File]::WriteAllBytes($temp, $encoded.Bytes)
        if ($targetExists) {
            # File.Replace needs a real backup path on .NET Framework; a null
            # third argument throws "path is not of a legal form". Always make
            # one, then delete it after success when the caller did not ask to
            # keep a user-visible backup.
            $backup = Gd-NewBackupPath -Path $Path
            [System.IO.File]::Replace($temp, $Path, $backup, $true)
            if (-not $CreateBackup) {
                try { Remove-Item -LiteralPath $backup -Force -ErrorAction Stop; $backup = $null } catch { }
            }
        } else {
            [System.IO.File]::Move($temp, $Path)
        }
    } catch {
        if (Test-Path -LiteralPath $temp) {
            try { Remove-Item -LiteralPath $temp -Force -ErrorAction Stop } catch { }
        }
        # A backup is a recovery copy. Never delete it on failure: File.Replace
        # can fail after creating it, and it may be the only complete original.
        throw
    }
    return [pscustomobject]@{
        Path = $Path
        BackupPath = $backup
        Encoding = $encoded.Encoding
        EncodingLabel = $encoded.Label
        Bytes = $encoded.Bytes.Length
        Text = $text
    }
}

# ---------------------------------------------------------------------------
# Environment overrides
# ---------------------------------------------------------------------------

function Get-GdEnvironmentOverrides {
    $items = @()
    $map = @(
        @{ Name = 'GDMOD_Outputs_Enabled'; Label = 'Routing enabled'; Scope = 'Routing' },
        @{ Name = 'GDMOD_Outputs_MissingMonitor'; Label = 'Missing-monitor policy'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_Enabled'; Label = 'Main output enabled'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_Monitor'; Label = 'Main monitor'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_X'; Label = 'Main X'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_Y'; Label = 'Main Y'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_Width'; Label = 'Main width'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_Height'; Label = 'Main height'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputMain_Fit'; Label = 'Main fit'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_Enabled'; Label = 'Left output enabled'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_Monitor'; Label = 'Left monitor'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_X'; Label = 'Left X'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_Y'; Label = 'Left Y'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_Width'; Label = 'Left width'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_Height'; Label = 'Left height'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_Fit'; Label = 'Left fit'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputLeft_RenderLive2D'; Label = 'Left Live2D characters'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_Enabled'; Label = 'Right output enabled'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_Monitor'; Label = 'Right monitor'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_X'; Label = 'Right X'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_Y'; Label = 'Right Y'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_Width'; Label = 'Right width'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_Height'; Label = 'Right height'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_Fit'; Label = 'Right fit'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputRight_RenderLive2D'; Label = 'Right Live2D characters'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_Enabled'; Label = 'Touch output enabled'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_Monitor'; Label = 'Touch monitor'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_X'; Label = 'Touch X'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_Y'; Label = 'Touch Y'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_Width'; Label = 'Touch width'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_Height'; Label = 'Touch height'; Scope = 'Routing' },
        @{ Name = 'GDMOD_OutputTouch_Fit'; Label = 'Touch fit'; Scope = 'Routing' },
        @{ Name = 'GDMOD_Width'; Label = 'Display width'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_Height'; Label = 'Display height'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_Refresh'; Label = 'Refresh rate'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_DisableLive2D'; Label = 'Disable Live2D'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_DisableSideCompositing'; Label = 'Disable side compositing'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_AnimationTiming'; Label = 'Animation timing'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_Diagnostics'; Label = 'Diagnostics'; Scope = 'Rendering' },
        @{ Name = 'GDMOD_NoteSmoothing'; Label = 'Note smoothing'; Scope = 'Rendering' }
    )
    foreach ($entry in $map) {
        $value = [System.Environment]::GetEnvironmentVariable($entry.Name, 'Process')
        if (-not [string]::IsNullOrEmpty($value)) {
            $items += [pscustomobject]@{ Name = $entry.Name; Label = $entry.Label; Scope = $entry.Scope; Value = $value }
        }
    }
    return $items
}

# ---------------------------------------------------------------------------
# UI state snapshots and dirtiness
# ---------------------------------------------------------------------------

function Get-GdModelSnapshot {
    param($Model)
    $snapshot = [ordered]@{}
    $masterOn = ($Model.Routing.Enabled.Valid -and $Model.Routing.Enabled.Value)
    foreach ($key in $script:GdDisplayKeys) {
        $field = $Model.Display.$key
        $decision = Gd-FieldPlanValue -Field $field
        $snapshot['display.' + $key] = [pscustomobject]@{ Write = $decision.Write; Value = $decision.Value; Valid = $field.Valid }
    }
    foreach ($key in @('Enabled', 'MissingMonitor')) {
        $field = $Model.Routing.$key
        $decision = Gd-FieldPlanValue -Field $field
        $snapshot['outputs.' + $key] = [pscustomobject]@{ Write = $decision.Write; Value = $decision.Value; Valid = $field.Valid }
    }
    foreach ($definition in $script:GdRoleDefinitions) {
        $route = $Model.Routing.Routes[$definition.Key]
        foreach ($key in @('Enabled', 'Monitor', 'X', 'Y', 'Width', 'Height', 'Fit')) {
            $field = $route.$key
            $force = $false
            if ($key -eq 'Enabled') { $force = ($route.SectionPresent -or $route.Enabled.Value) }
            if ($key -eq 'Monitor') { $force = ($masterOn -and $route.Enabled.Value -and -not [string]::IsNullOrEmpty($route.Monitor.Value)) }
            $decision = Gd-FieldPlanValue -Field $field -Force $force
            $snapshot['route.' + $definition.Key + '.' + $key] = [pscustomobject]@{ Write = $decision.Write; Value = $decision.Value; Valid = $field.Valid }
        }
        if ($route.HasRenderLive2D) {
            $renderDecision = Gd-FieldPlanValue -Field $route.RenderLive2D
            $snapshot['route.' + $definition.Key + '.RenderLive2D'] = [pscustomobject]@{ Write = $renderDecision.Write; Value = $renderDecision.Value; Valid = $route.RenderLive2D.Valid }
        }
    }
    return $snapshot
}

function Test-GdModelDirty {
    param($Model, $BaselineSnapshot)
    if ($null -eq $BaselineSnapshot) { return $false }
    $current = Get-GdModelSnapshot -Model $Model
    foreach ($key in $BaselineSnapshot.Keys) {
        if (-not $current.Contains($key)) { return $true }
        $a = $BaselineSnapshot[$key]
        $b = $current[$key]
        if ([bool]$a.Write -ne [bool]$b.Write) { return $true }
        if ($a.Write -and [string]$a.Value -cne [string]$b.Value) { return $true }
    }
    return $false
}

# ---------------------------------------------------------------------------
# Native monitor enumeration and DPI helper (loaded only by the GUI entry)
# ---------------------------------------------------------------------------

function Initialize-GdNative {
    if ('GdArenaConfigNative' -as [type]) { return $true }
    $source = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

public sealed class GdArenaMonitorInfo
{
    public string Device;
    public string Target;
    public string Name;
    public string AdapterName;
    public int Number;
    public int Left;
    public int Top;
    public int Right;
    public int Bottom;
    public bool Primary;
    public int Width { get { return Right - Left; } }
    public int Height { get { return Bottom - Top; } }
    public string Label;
}

public static class GdArenaConfigNative
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DISPLAY_DEVICE
    {
        public int cb;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString;
        public int StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct POINT
    {
        public int x;
        public int y;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DEVMODE
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public short dmSpecVersion;
        public short dmDriverVersion;
        public short dmSize;
        public short dmDriverExtra;
        public int dmFields;
        public POINT dmPosition;
        public int dmDisplayOrientation;
        public int dmDisplayFixedOutput;
        public short dmColor;
        public short dmDuplex;
        public short dmYResolution;
        public short dmTTOption;
        public short dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public short dmLogPixels;
        public int dmBitsPerPel;
        public int dmPelsWidth;
        public int dmPelsHeight;
        public int dmDisplayFlags;
        public int dmDisplayFrequency;
        public int dmICMMethod;
        public int dmICMIntent;
        public int dmMediaType;
        public int dmDitherType;
        public int dmReserved1;
        public int dmReserved2;
        public int dmPanningWidth;
        public int dmPanningHeight;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool EnumDisplayDevices(string lpDevice, uint iDevNum, ref DISPLAY_DEVICE lpDisplayDevice, uint dwFlags);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool EnumDisplaySettingsEx(string lpszDeviceName, int iModeNum, ref DEVMODE lpDevMode, uint dwFlags);

    [DllImport("user32.dll")]
    private static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    [DllImport("user32.dll")]
    private static extern bool SetProcessDPIAware();

    private const int DISPLAY_DEVICE_ATTACHED_TO_DESKTOP = 0x00000001;
    private const int DISPLAY_DEVICE_PRIMARY_DEVICE = 0x00000004;
    private const int DISPLAY_DEVICE_MIRRORING_DRIVER = 0x00000008;
    private const uint EDD_GET_DEVICE_INTERFACE_NAME = 0x00000001;

    public static bool EnableDpiAwareness()
    {
        try
        {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = -4
            if (SetProcessDpiAwarenessContext(new IntPtr(-4))) return true;
        }
        catch { }
        try { return SetProcessDPIAware(); }
        catch { return false; }
    }

    public static GdArenaMonitorInfo[] Enumerate()
    {
        List<GdArenaMonitorInfo> result = new List<GdArenaMonitorInfo>();
        for (uint i = 0; ; i++)
        {
            DISPLAY_DEVICE adapter = new DISPLAY_DEVICE();
            adapter.cb = Marshal.SizeOf(typeof(DISPLAY_DEVICE));
            if (!EnumDisplayDevices(null, i, ref adapter, 0)) break;
            if ((adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) == 0) continue;
            if ((adapter.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) != 0) continue;
            DEVMODE mode = new DEVMODE();
            mode.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
            if (!EnumDisplaySettingsEx(adapter.DeviceName, -1, ref mode, 0)) continue;
            DISPLAY_DEVICE monitor = new DISPLAY_DEVICE();
            monitor.cb = Marshal.SizeOf(typeof(DISPLAY_DEVICE));
            bool hasMonitor = EnumDisplayDevices(adapter.DeviceName, 0, ref monitor, EDD_GET_DEVICE_INTERFACE_NAME);

            GdArenaMonitorInfo info = new GdArenaMonitorInfo();
            info.Device = adapter.DeviceName;
            info.AdapterName = adapter.DeviceString;
            info.Target = hasMonitor ? monitor.DeviceID : "";
            info.Name = hasMonitor && !string.IsNullOrEmpty(monitor.DeviceString) ? monitor.DeviceString : adapter.DeviceString;
            info.Left = mode.dmPosition.x;
            info.Top = mode.dmPosition.y;
            info.Right = mode.dmPosition.x + mode.dmPelsWidth;
            info.Bottom = mode.dmPosition.y + mode.dmPelsHeight;
            info.Primary = (adapter.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0;
            info.Number = 0;
            string device = adapter.DeviceName ?? "";
            int p = device.LastIndexOf("DISPLAY", StringComparison.OrdinalIgnoreCase);
            if (p >= 0)
            {
                int n;
                if (int.TryParse(device.Substring(p + 7), out n)) info.Number = n;
            }
            string primary = info.Primary ? " \u2014 Primary" : "";
            info.Label = "Display " + info.Number + " (" + info.Width + " \u00d7 " + info.Height + ") \u2014 " + info.Name + primary;
            result.Add(info);
        }
        return result.ToArray();
    }
}
'@
    Add-Type -TypeDefinition $source -Language CSharp -ErrorAction Stop
    return $true
}

function Get-GdMonitors {
    Initialize-GdNative | Out-Null
    $native = [GdArenaConfigNative]::Enumerate()
    $monitors = @()
    foreach ($item in $native) {
        $monitors += [pscustomobject]@{
            Device = [string]$item.Device
            Target = [string]$item.Target
            Name = [string]$item.Name
            AdapterName = [string]$item.AdapterName
            Number = [int]$item.Number
            Left = [int]$item.Left
            Top = [int]$item.Top
            Right = [int]$item.Right
            Bottom = [int]$item.Bottom
            Width = [int]$item.Width
            Height = [int]$item.Height
            Primary = [bool]$item.Primary
            Label = [string]$item.Label
        }
    }
    return $monitors
}

function Enable-GdDpiAwareness {
    Initialize-GdNative | Out-Null
    return [GdArenaConfigNative]::EnableDpiAwareness()
}

function New-GdSyntheticMonitor {
    param(
        [string]$Device,
        [string]$Target,
        [string]$Name = 'Synthetic Display',
        [int]$Left = 0,
        [int]$Top = 0,
        [int]$Width = 1920,
        [int]$Height = 1080,
        [bool]$Primary = $false
    )
    $number = 0
    if ($Device -match 'DISPLAY(\d+)$') { $number = [int]$Matches[1] }
    $primaryText = $(if ($Primary) { ' — Primary' } else { '' })
    return [pscustomobject]@{
        Device = $Device
        Target = $Target
        Name = $Name
        AdapterName = $Name
        Number = $number
        Left = $Left
        Top = $Top
        Right = ($Left + $Width)
        Bottom = ($Top + $Height)
        Width = $Width
        Height = $Height
        Primary = $Primary
        Label = "Display $number ($Width × $Height) — $Name$primaryText"
    }
}
