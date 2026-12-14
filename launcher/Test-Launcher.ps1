param([string]$PreviewDirectory, [string]$PortablePackage, [string]$InstallerFixture)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
function Invoke-DotNet([string[]]$Arguments) {
    & dotnet @Arguments
    if ($LASTEXITCODE -ne 0) { throw "dotnet failed with exit code $LASTEXITCODE" }
}
foreach ($project in @('App/App.csproj', 'Bootstrap/Bootstrap.csproj', 'PatchTool/PatchTool.csproj', 'SetupGuard/SetupGuard.csproj')) {
    Invoke-DotNet -Arguments @('build', (Join-Path $root $project), '-c', 'Release')
}
$baseline = Join-Path $root 'Fixture/bin/baseline'
$upgrade = Join-Path $root 'Fixture/bin/upgrade'
$fixtureProject = Join-Path $root 'Fixture/Fixture.csproj'
Invoke-DotNet -Arguments @('build', $fixtureProject, '-c', 'Release', '-p:Version=0.1.0', '-o', $baseline)
Invoke-DotNet -Arguments @('build', $fixtureProject, '-c', 'Release', '-p:Version=0.2.0', '-o', $upgrade)

$run = @('run', '--project', (Join-Path $root 'Tests/Tests.csproj'), '-c', 'Release', '--',
    $baseline, $upgrade, (Join-Path $root 'Bootstrap/bin/Release/net10.0-windows'))
if ($PreviewDirectory) {
    $run += @('--preview', $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PreviewDirectory))
}
if ($PortablePackage) {
    $run += @('--portable', (Resolve-Path -LiteralPath $PortablePackage).ProviderPath)
}
if ($InstallerFixture) {
    $run += @('--installer', (Resolve-Path -LiteralPath $InstallerFixture).ProviderPath)
}
Invoke-DotNet -Arguments $run
