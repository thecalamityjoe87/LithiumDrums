# Usage: scripts/package.ps1 [-Preset debug|release] [-OutputDirectory dist] [-NoInstaller]
#                            [-StageOnly | -FromStaging]
#
# Builds, then creates in the output folder:
#   Lithium_Drums-<version>-windows-x86_64-setup.exe   the graphical installer (needs Inno Setup 6 or 7)
#   Lithium_Drums-<version>-windows-x86_64.zip         the same files, for installing by hand
#
# The files go into a staging folder in the output folder first. -StageOnly
# stops there and keeps it; -FromStaging skips the build and packages that
# folder. The release workflow signs the staged programs in between (see
# packaging/windows/signpath.ps1).
[CmdletBinding()]
param(
    [ValidateSet("debug", "release")]
    [string]$Preset = "release",
    [string]$OutputDirectory = "dist",
    [switch]$NoInstaller,
    [switch]$StageOnly,
    [switch]$FromStaging
)

$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Version = (Select-String -Path (Join-Path $Root "CMakeLists.txt") `
    -Pattern '^project\(LithiumDrums VERSION ([^ )]+)' | Select-Object -First 1).Matches.Groups[1].Value
if ([string]::IsNullOrWhiteSpace($Version)) {
    throw "Could not determine the project version from CMakeLists.txt"
}

# The installer only installs on 64-bit Windows (ArchitecturesAllowed in the .iss).
$PackageName = "Lithium_Drums-$Version-windows-x86_64"
$Output = Join-Path $Root $OutputDirectory
$Staging = Join-Path $Output $PackageName
$Archive = "$Staging.zip"

if ($FromStaging) {
    if (-not (Test-Path $Staging -PathType Container)) {
        throw "Nothing staged in $Staging; run with -StageOnly first"
    }
} else {
    # Only what gets packaged. The tests and generator tools are not shipped, so
    # they should not cost build time here or be able to stop a release (MSVC
    # 14.52 crashed with an internal compiler error on tests/SwapTests.cpp).
    & (Join-Path $Root "scripts/build.ps1") -Preset $Preset -BuildArguments @(
        "--target", "LithiumDrums_VST3", "LithiumDrums_CLAP", "LithiumDrums_Standalone", "LithiumImport")

    $configuration = if ($Preset -eq "release") { "Release" } else { "Debug" }
    $Artifacts = Join-Path $Root "build\$Preset\LithiumDrums_artefacts\$configuration"
    if (-not (Test-Path $Artifacts -PathType Container)) {
        throw "Build artifacts not found: $Artifacts"
    }

    Remove-Item $Staging -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path `
        "$Staging\plugins", "$Staging\standalone", "$Staging\tools", "$Staging\presets" | Out-Null

    function Copy-Required([string]$Source, [string]$Destination) {
        if (-not (Test-Path $Source)) {
            throw "Expected build output not found: $Source"
        }
        Copy-Item $Source $Destination -Recurse -Force
    }

    Copy-Required "$Artifacts\VST3\Lithium Drums.vst3" "$Staging\plugins"
    Copy-Required "$Artifacts\CLAP\Lithium Drums.clap" "$Staging\plugins"
    Copy-Required "$Artifacts\Standalone\Lithium Drums.exe" "$Staging\standalone"
    Copy-Required "$Root\assets\presets\*" "$Staging\presets"
    Copy-Required "$Root\README.md" $Staging
    Copy-Required "$Root\LICENSE" $Staging

    $Importer = Join-Path $Root "build\$Preset\LithiumImport_artefacts\$configuration\LithiumImport.exe"
    if (Test-Path $Importer) {
        Copy-Required $Importer "$Staging\tools"
    }

    # The notices are built from the license files of the fetched dependencies.
    $Python = if (Get-Command python3 -ErrorAction SilentlyContinue) { "python3" } else { "python" }
    & $Python -I (Join-Path $Root "scripts\third-party-notices.py") (Join-Path $Root "build\_deps") "$Staging\THIRD-PARTY-NOTICES.txt"
    if ($LASTEXITCODE -ne 0) { throw "Could not write the third-party notices" }
}

if ($StageOnly) {
    Write-Host "Staged $Staging"
    return
}

Remove-Item $Archive -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $Output | Out-Null
Compress-Archive -Path $Staging -DestinationPath $Archive
Write-Host "Created $Archive"

if (-not $NoInstaller) {
    # ISCC on the PATH, or a default install of Inno Setup 7 or 6.
    $Candidates = @((Get-Command iscc -ErrorAction SilentlyContinue).Source,
        "$env:ProgramFiles\Inno Setup 7\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 7\ISCC.exe",
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { $_ -and (Test-Path $_) }
    $IsccPath = $Candidates | Select-Object -First 1
    if (-not $IsccPath) {
        throw "Inno Setup not found (winget install JRSoftware.InnoSetup), or pass -NoInstaller"
    }
    & $IsccPath "/DAppVersion=$Version" "/DStaging=$Staging" "/DOutputDir=$Output" `
        (Join-Path $Root "packaging\windows\LithiumDrums.iss")
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed" }
}

Remove-Item $Staging -Recurse -Force
