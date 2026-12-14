#Requires -Version 7.0
param([Parameter(Mandatory)][string]$IsccPath, [string]$PortablePackage, [string]$PreviewDirectory)

$ErrorActionPreference = 'Stop'
$case = [IO.Directory]::CreateTempSubdirectory('quasar-installer-fixtures-').FullName
$id = [Guid]::NewGuid().ToString('N')
$player = Join-Path $case 'Test player'
$keys = [IO.Directory]::CreateTempSubdirectory('quasar-fixture-signing-').FullName
$pub = Join-Path $keys 'fixture-public.pem'
$priv = Join-Path $keys 'fixture-private.pem'
$rsa = [Security.Cryptography.RSA]::Create(3072)
$passed = $false
try {
    [IO.File]::WriteAllText($pub, $rsa.ExportSubjectPublicKeyInfoPem())
    [IO.File]::WriteAllText($priv, $rsa.ExportPkcs8PrivateKeyPem())
    $build = @{}
    foreach ($version in @('0.2.0','0.2.1','0.2.2')) {
        $build[$version] = Join-Path $case $version
        $minimum = if ($version -eq '0.2.2') { $version } else { '0.2.0' }
        & (Join-Path $PSScriptRoot 'Package-Launcher.ps1') -Version $version -OutputDirectory $build[$version] `
            -IncludeInstaller -IsccPath $IsccPath -MinimumBootstrap $minimum -FixtureId $id -FixturePlayerRoot $player `
            -PublicKeyPem $pub -SigningKeyPem $priv
    }
    $plan = Join-Path $case 'installer-fixture.json'
    @{
        root = $case
        id = $id
        publicKeyPath = $pub
        baseline = $build['0.2.0']
        update = $build['0.2.1']
        nextBootstrap = $build['0.2.2']
        player = $player
    } | ConvertTo-Json | Set-Content -LiteralPath $plan -Encoding utf8NoBOM
    $latest = $build['0.2.2']
    & dotnet run --project (Join-Path $PSScriptRoot 'PatchTool/PatchTool.csproj') -c Release -- verify-release `
        (Join-Path $latest 'quasar-win-x64-v2.json') (Join-Path $latest 'quasar-win-x64-v2.sig') $pub
    if ($LASTEXITCODE -ne 0) { throw 'Fixture release verification failed.' }
    $options = @{ InstallerFixture = $plan }
    if ($PortablePackage) { $options.PortablePackage = $PortablePackage }
    if ($PreviewDirectory) { $options.PreviewDirectory = $PreviewDirectory }
    & (Join-Path $PSScriptRoot 'Test-Launcher.ps1') @options
    $passed = $true
} finally {
    $rsa.Dispose()
    [IO.File]::Delete($pub)
    [IO.File]::Delete($priv)
    [IO.Directory]::Delete($keys)
    if ($passed) {
        $casePath = [IO.Path]::GetFullPath($case)
        if (![IO.Path]::GetDirectoryName($casePath).Equals([IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()),
            [StringComparison]::OrdinalIgnoreCase) -or ![IO.Path]::GetFileName($casePath).StartsWith('quasar-installer-fixtures-')) {
            throw 'Unexpected installer fixture cleanup path.'
        }
        [IO.Directory]::Delete($casePath, $true)
    } else {
        Write-Host "Installer fixture files and logs are available at $case"
    }
}
