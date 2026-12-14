namespace Quasar.Launcher;

internal enum OriginalReports { Unchecked, Unavailable, Waiting, Valid, Invalid, TimedOut }

internal sealed record OriginalInputStatus(bool? Connected, OriginalReports Reports, bool? Lights, string? Guidance = null)
{
    public static readonly OriginalInputStatus Unchecked = new(null, OriginalReports.Unchecked, null);

    public string Summary =>
        $"Connection: {Connected switch { true => "detected", false => "not detected", _ => "unchecked" }}\n" +
        $"Input reports: {Reports switch
        {
            OriginalReports.Valid => "valid", OriginalReports.Invalid => "invalid", OriginalReports.TimedOut => "timed out",
            OriginalReports.Waiting => "waiting for input", OriginalReports.Unavailable => "unavailable", _ => "unchecked"
        }}\n" +
        $"Light capability: {Lights switch { true => "output endpoint detected", false => "no output endpoint", _ => "unverified" }}";
}
