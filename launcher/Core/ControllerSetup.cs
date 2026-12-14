namespace Quasar;

public enum ControllerKind { Gamepad, Joystick }

public sealed record ControllerDevice(string Id, string Name, ControllerKind Kind, bool Persistent, string[] Controls)
{
    public bool Supports(IEnumerable<Binding> bindings) => bindings.All(binding => Controls.Contains(binding.Control));
    public override string ToString() => Persistent ? Name : $"{Name} · this connection";
}

public static class ControllerReassignment
{
    public static InputProfile Replace(InputProfile profile, string missingId, string confirmedId,
        IEnumerable<ControllerDevice> connected)
    {
        var devices = connected.ToArray();
        if (devices.Any(device => device.Id == missingId))
            throw new InvalidOperationException("The saved controller has returned. Keep its existing bindings.");
        var bindings = profile.Bindings.Where(binding => binding.Device == missingId).ToArray();
        var matches = devices.Where(device => device.Id == confirmedId).ToArray();
        if (bindings.Length == 0 || matches.Length != 1 || !matches[0].Supports(bindings))
            throw new InvalidOperationException("The selected controller cannot replace those bindings. Reconnect it or bind the actions individually.");
        var target = matches[0];
        var reassigned = profile with
        {
            Bindings = profile.Bindings.Select(binding => binding.Device == missingId
                ? binding with { Device = target.Id, DeviceName = target.Name } : binding).ToArray()
        };
        if (reassigned.Conflicts().Except(profile.Conflicts()).Any())
            throw new InvalidOperationException("Reassignment would create binding conflicts. Resolve them first.");
        return reassigned.Validate();
    }
}

public sealed record PedalEndpoints(double Released, double Pressed)
{
    [System.Text.Json.Serialization.JsonIgnore]
    public bool Valid => double.IsFinite(Released) && double.IsFinite(Pressed) &&
        Math.Min(Released, Pressed) >= -1 && Math.Max(Released, Pressed) <= 1 && Math.Abs(Released - Pressed) >= 0.15;
}

public enum CalibrationStage { CenterStick, StickTravel, ReleasePedal, PressPedal, Review, Canceled }

public sealed class GuidedCalibration
{
    private readonly Binding original;
    private readonly Queue<double> still = new();
    private double center, minimum, maximum;
    private Binding? result;

    public GuidedCalibration(Binding original, bool pedal)
    {
        this.original = original;
        Stage = pedal ? CalibrationStage.ReleasePedal : CalibrationStage.CenterStick;
    }

    public CalibrationStage Stage { get; private set; }
    public double? Latest { get; private set; }
    public Binding? Result => Stage == CalibrationStage.Review ? result : null;

    public bool CanContinue => Latest is not null && Stage switch
    {
        CalibrationStage.CenterStick or CalibrationStage.ReleasePedal => Still,
        CalibrationStage.StickTravel => center - minimum >= .12 && maximum - center >= .12,
        CalibrationStage.PressPedal => Still && new PedalEndpoints(center, still.Average()).Valid,
        _ => false
    };

    private bool Still => still.Count >= 8 && still.Max() - still.Min() <= .04;

    public void Sample(double? reading)
    {
        if (Stage is CalibrationStage.Canceled or CalibrationStage.Review)
            return;
        Latest = reading is double current && double.IsFinite(current) && current is >= -1 and <= 1 ? current : null;
        if (Latest is not double value)
        {
            still.Clear();
            if (Stage == CalibrationStage.StickTravel)
                minimum = maximum = center;
            return;
        }
        if (Stage == CalibrationStage.StickTravel)
        {
            minimum = Math.Min(minimum, value);
            maximum = Math.Max(maximum, value);
        }
        else
        {
            still.Enqueue(value);
            if (still.Count > 8)
                still.Dequeue();
        }
    }

    public void Continue()
    {
        if (!CanContinue)
            throw new InvalidOperationException("Finish capturing the current calibration step.");
        switch (Stage)
        {
            case CalibrationStage.CenterStick:
                center = minimum = maximum = still.Average();
                Stage = CalibrationStage.StickTravel;
                break;
            case CalibrationStage.StickTravel:
                result = original with { Minimum = minimum, Center = center, Maximum = maximum, Pedal = null };
                Stage = CalibrationStage.Review;
                break;
            case CalibrationStage.ReleasePedal:
                center = still.Average();
                Stage = CalibrationStage.PressPedal;
                break;
            case CalibrationStage.PressPedal:
                result = original with { Direction = 0, Invert = false, Pedal = new(center, still.Average()) };
                Stage = CalibrationStage.Review;
                break;
        }
        still.Clear();
    }

    public void Cancel()
    {
        result = null;
        Stage = CalibrationStage.Canceled;
    }
}
