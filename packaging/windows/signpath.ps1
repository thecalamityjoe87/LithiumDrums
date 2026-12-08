# Moves the programs in a staged Windows build to and from SignPath, the free
# code signing service for open-source projects. Used by the release workflow
# between `package.ps1 -StageOnly` and `package.ps1 -FromStaging`:
#
#   signpath.ps1 -Collect -Output dist -Folder dist\unsigned
#       copies the programs from the staging folder in dist into one flat
#       folder, which the workflow uploads for signing
#   signpath.ps1 -Restore -Output dist -Folder dist\signed [-RequireTrusted]
#       puts the signed copies back in the staging folder and checks that
#       each is signed; with -RequireTrusted, by a certificate Windows trusts
#       (SignPath's test certificate isn't one)
#
# The plugins are renamed to .dll for the trip. They are DLLs, but SignPath
# picks the files to sign by extension and knows .exe and .dll, not .vst3 or
# .clap. A signature doesn't cover the file name, so the name can change back.
[CmdletBinding()]
param(
    [Parameter(Mandatory, ParameterSetName = "Collect")] [switch]$Collect,
    [Parameter(Mandatory, ParameterSetName = "Restore")] [switch]$Restore,
    [Parameter(Mandatory)] [string]$Output,
    [Parameter(Mandatory)] [string]$Folder,
    [Parameter(ParameterSetName = "Restore")] [switch]$RequireTrusted
)

$ErrorActionPreference = "Stop"

$Staging = @(Get-ChildItem $Output -Directory -Filter "Lithium_Drums-*-windows-*")
if ($Staging.Count -ne 1) {
    throw "Expected one staged build in $Output, found $($Staging.Count)"
}
$Staging = $Staging[0].FullName

# Name to sign under, and the file's place in the staging folder. The VST3
# binary sits in the bundle's architecture folder (x86_64-win).
$Vst3 = Get-ChildItem "$Staging\plugins\Lithium Drums.vst3\Contents\*-win\Lithium Drums.vst3" | Select-Object -First 1
if (-not $Vst3) { throw "No VST3 binary in $Staging\plugins" }
$Programs = [ordered]@{
    "Lithium Drums.exe"      = "$Staging\standalone\Lithium Drums.exe"
    "Lithium Drums.vst3.dll" = $Vst3.FullName
    "Lithium Drums.clap.dll" = "$Staging\plugins\Lithium Drums.clap"
    "LithiumImport.exe"      = "$Staging\tools\LithiumImport.exe"
}

if ($Collect) {
    New-Item -ItemType Directory -Force -Path $Folder | Out-Null
    foreach ($name in $Programs.Keys) {
        # The importer is optional in a build; the rest must be there.
        if (Test-Path $Programs[$name]) {
            Copy-Item $Programs[$name] (Join-Path $Folder $name) -Force
        } elseif ($name -ne "LithiumImport.exe") {
            throw "Expected build output not found: $($Programs[$name])"
        }
    }
} else {
    foreach ($name in $Programs.Keys) {
        $signed = Join-Path $Folder $name
        if (-not (Test-Path $Programs[$name])) { continue }
        if (-not (Test-Path $signed)) { throw "SignPath returned no signed $name" }
        Copy-Item $signed $Programs[$name] -Force

        # Fails here, rather than in a user's download, if a file came back
        # unsigned or signed wrongly.
        $signature = Get-AuthenticodeSignature $Programs[$name]
        if (-not $signature.SignerCertificate -or ($RequireTrusted -and $signature.Status -ne "Valid")) {
            throw "$name is not validly signed: $($signature.StatusMessage)"
        }
        Write-Host "Signed $name by $($signature.SignerCertificate.Subject)"
    }
}
