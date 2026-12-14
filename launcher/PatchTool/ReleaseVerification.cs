using System.Security.Cryptography;
using Quasar;

internal static class ReleaseVerification
{
    public static void Verify(string manifestPath, string signaturePath, string publicKeyPath)
    {
        var manifest = UpdateVerification.VerifyManifest(
            Storage.ReadBytes(manifestPath, UpdateVerification.ManifestLimit),
            Storage.ReadBytes(signaturePath, 384),
            File.ReadAllText(publicKeyPath));
        var directory = Path.GetDirectoryName(Path.GetFullPath(manifestPath))!;
        foreach (var asset in new[] { manifest.Setup, manifest.Portable }.OfType<DistributionAsset>())
            UpdateVerification.VerifyDistribution(asset, Path.Combine(directory, asset.Asset));

        foreach (var patch in manifest.RuntimePatches ?? [])
        {
            using var input = File.OpenRead(Path.Combine(directory, patch.Asset));
            if (input.Length != patch.Size ||
                !Convert.ToHexString(SHA256.HashData(input)).Equals(patch.Sha256, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Runtime patch size or SHA-256 mismatch for {patch.Asset}.");
        }

        var checkedAssets = Directory.CreateTempSubdirectory("quasar-verify-").FullName;
        try
        {
            if (manifest.Launcher is { } launcher)
            {
                var extracted = Path.Combine(checkedAssets, "launcher");
                UpdateVerification.Extract(launcher, Path.Combine(directory, launcher.Asset), extracted, launcher: true);
                if (InstallerMaintenance.FileVersion(Path.Combine(extracted, "Quasar.Launcher.dll")) != Version.Parse(launcher.Version))
                    throw new InvalidDataException("Launcher file version differs from the signed version.");
            }
            if (manifest.Runtime is { } runtime)
            {
                var extracted = Path.Combine(checkedAssets, "runtime");
                UpdateVerification.Extract(runtime, Path.Combine(directory, runtime.Asset), extracted, launcher: false);
                if (Storage.Read<RuntimeManifest>(Path.Combine(extracted, "quasar-runtime.json")).Version != runtime.Version)
                    throw new InvalidDataException("Runtime version differs from the signed version.");
            }
        }
        finally
        {
            Storage.RequireOrdinaryPath(checkedAssets);
            Directory.Delete(checkedAssets, recursive: true);
        }
    }
}
