#Requires -Version 7.0
[CmdletBinding()]
param(
    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$Version = '0.2.0',
    [string]$OutputDirectory,
    [string]$PublicKeyPem,
    [string]$SigningKeyPem,
    [switch]$IncludeInstaller,
    [string]$IsccPath,
    [string]$SetupSigningScript,
    [string]$MinimumBootstrap = '0.2.0',
    [ValidatePattern('^[A-Za-z0-9-]{1,40}$')][string]$FixtureId,
    [string]$FixturePlayerRoot,
    [version]$MinimumRuntime = '1.0.0',
    [version]$MaximumRuntimeExclusive = '2.0.0'
)

$ErrorActionPreference = 'Stop'
if (([version]$Version).ToString(3) -cne $Version) { throw 'Use canonical major.minor.patch numbering.' }
if ($MinimumRuntime -ge $MaximumRuntimeExclusive) { throw 'The runtime range must be increasing.' }
if ($SigningKeyPem -and !$PublicKeyPem) { throw 'Signing requires the matching public key to be embedded.' }
if ($SetupSigningScript -and !$IncludeInstaller) { throw 'SetupSigningScript requires IncludeInstaller.' }
if ($IncludeInstaller -and (([version]$MinimumBootstrap).ToString(3) -cne $MinimumBootstrap -or
    ([version]$MinimumBootstrap) -gt ([version]$Version))) {
    throw 'MinimumBootstrap must use major.minor.patch and be no higher than Version.'
}
if ([bool]$FixtureId -ne [bool]$FixturePlayerRoot -or ($FixtureId -and !$IncludeInstaller)) {
    throw 'Fixture identity and player root are accepted together for installer testing.'
}
if ($FixturePlayerRoot -and (![IO.Path]::IsPathFullyQualified($FixturePlayerRoot) -or $FixturePlayerRoot -match '["{}\r\n]')) {
    throw 'Use an absolute fixture player directory with no quotes or braces.'
}
$paths = @()
if ($PublicKeyPem) {
    $PublicKeyPem = (Resolve-Path -LiteralPath $PublicKeyPem).ProviderPath
    if (![IO.File]::ReadAllText($PublicKeyPem).Contains('-----BEGIN PUBLIC KEY-----')) {
        throw 'Use a SubjectPublicKeyInfo public key PEM.'
    }
    $paths += "-p:QuasarPublicKey=$PublicKeyPem"
}

$signer = $null
$public = $null
if (!$OutputDirectory) {
    $OutputDirectory = Join-Path $PSScriptRoot "artifacts/package-$Version-$([guid]::NewGuid().ToString('N'))"
}
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
if (Test-Path -LiteralPath $output) { throw 'Choose a new output directory.' }
[IO.Directory]::CreateDirectory($output) | Out-Null
$work = Join-Path $output 'build'
$appFiles = @('Quasar.Launcher.exe', 'Quasar.Launcher.dll', 'Quasar.Launcher.deps.json',
    'Quasar.Launcher.runtimeconfig.json', 'Core.dll')
$bootstrapFiles = @('ProjectQuasar.exe', 'ProjectQuasar.dll', 'ProjectQuasar.deps.json',
    'ProjectQuasar.runtimeconfig.json', 'Core.dll')

function Publish([string]$Project, [string]$Name) {
    $destination = Join-Path $work $Name
    & dotnet publish (Join-Path $PSScriptRoot $Project) -c Release --self-contained false --artifacts-path (Join-Path $work 'dotnet') "-p:Version=$Version" -p:DebugType=None -o $destination @paths
    if ($LASTEXITCODE -ne 0) { throw "Publishing $Name failed with exit code $LASTEXITCODE." }
}

function Add-ArchiveFiles($Zip, [string]$From, [string]$Prefix, $Names) {
    foreach ($name in $Names) {
        $file = Join-Path $From $name
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($Zip, $file, "$Prefix$name") | Out-Null
    }
}

try {
    if ($PublicKeyPem) {
        $public = [Security.Cryptography.RSA]::Create()
        $public.ImportFromPem([IO.File]::ReadAllText($PublicKeyPem))
        if ($public.KeySize -ne 3072) { throw 'Release signing requires an RSA-3072 public key.' }
    }
    if ($SigningKeyPem) {
        $signer = [Security.Cryptography.RSA]::Create()
        $signer.ImportFromPem([IO.File]::ReadAllText((Resolve-Path -LiteralPath $SigningKeyPem).ProviderPath))
        if ($signer.ExportSubjectPublicKeyInfoPem() -ne $public.ExportSubjectPublicKeyInfoPem()) {
            throw 'The private signing key does not match the embedded public key.'
        }
    }

    Publish 'App/App.csproj' app
    Publish 'Bootstrap/Bootstrap.csproj' bootstrap
    if ($IncludeInstaller) {
        Publish 'SetupGuard/SetupGuard.csproj' guard
        [IO.File]::WriteAllText((Join-Path $work 'quasar-setup.marker'), 'Project Quasar Setup format 1')
        if (!$IsccPath) {
            $command = Get-Command ISCC.exe -ErrorAction SilentlyContinue
            if ($command) { $IsccPath = $command.Source }
        }
        if (!$IsccPath) { throw 'Supply the Inno Setup 7 compiler with -IsccPath or put ISCC.exe on PATH.' }
        $compiler = (Resolve-Path -LiteralPath $IsccPath).ProviderPath
        $definitions = @("/DQuasarVersion=$Version", "/DQuasarBuild=$work", "/DQuasarOutput=$output")
        if ($FixtureId) {
            $definitions += @("/DQuasarDisplayName=Project Quasar Fixture $FixtureId",
                "/DQuasarAppId=ProjectQuasar.Fixture.$FixtureId", "/DQuasarFixturePlayer=$FixturePlayerRoot")
        }
        & $compiler /Qp @definitions (Join-Path $PSScriptRoot 'Installer/ProjectQuasar.iss')
        if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed with exit code $LASTEXITCODE." }
        if ($SetupSigningScript) {
            $setupPath = Join-Path $output "quasar-setup-$Version-win-x64.exe"
            $signScript = (Resolve-Path -LiteralPath $SetupSigningScript).ProviderPath
            & $signScript $setupPath
            if ((Get-AuthenticodeSignature -LiteralPath $setupPath).Status -ne 'Valid') {
                throw 'The Setup signing script did not produce a trusted Authenticode signature.'
            }
        }
    }
    $app = Join-Path $work 'app'
    $bootstrap = Join-Path $work 'bootstrap'
    $portable = Join-Path $output "quasar-portable-$Version-win-x64.zip"
    $asset = "quasar-launcher-$Version-win-x64.zip"
    $update = Join-Path $output $asset
    $bundle = [IO.Compression.ZipFile]::Open($portable, [IO.Compression.ZipArchiveMode]::Create)
    try {
        Add-ArchiveFiles $bundle $app 'bundled/' $appFiles
        Add-ArchiveFiles $bundle $bootstrap '' $bootstrapFiles
    } finally { $bundle.Dispose() }
    $bundle = [IO.Compression.ZipFile]::Open($update, [IO.Compression.ZipArchiveMode]::Create)
    try { Add-ArchiveFiles $bundle $app '' $appFiles }
    finally { $bundle.Dispose() }

    $expanded = ($appFiles | ForEach-Object { (Get-Item -LiteralPath (Join-Path $app $_)).Length } | Measure-Object -Sum).Sum
    $manifest = [ordered]@{
        schema = 1
        platform = 'win-x64'
        contract = 1
        minimumRuntime = $MinimumRuntime.ToString()
        maximumRuntimeExclusive = $MaximumRuntimeExclusive.ToString()
        launcher = [ordered]@{
            version = $Version
            asset = $asset
            size = (Get-Item -LiteralPath $update).Length
            expandedSize = [long]$expanded
            sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $update).Hash
        }
    }
    $manifestStem = 'quasar-win-x64'
    if ($IncludeInstaller) {
        function DistributionMetadata([string]$Name) {
            $file = Join-Path $output $Name
            return [ordered]@{
                version = $Version
                asset = $Name
                size = (Get-Item -LiteralPath $file).Length
                sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash
            }
        }
        $manifest.schema = 2
        $manifest.minimumBootstrap = $MinimumBootstrap
        $manifest.setup = DistributionMetadata "quasar-setup-$Version-win-x64.exe"
        $manifest.portable = DistributionMetadata ([IO.Path]::GetFileName($portable))
        $manifestStem = 'quasar-win-x64-v2'
    }
    $bytes = [Text.Encoding]::UTF8.GetBytes(($manifest | ConvertTo-Json -Depth 6))
    [IO.File]::WriteAllBytes((Join-Path $output "$manifestStem.json"), $bytes)
    if ($signer) {
        $signature = $signer.SignData($bytes, [Security.Cryptography.HashAlgorithmName]::SHA256,
            [Security.Cryptography.RSASignaturePadding]::Pss)
        [IO.File]::WriteAllBytes((Join-Path $output "$manifestStem.sig"), $signature)
    }
    Write-Output "Launcher packages are in $output"
} finally {
    if ($public) { $public.Dispose() }
    if ($signer) { $signer.Dispose() }
}
