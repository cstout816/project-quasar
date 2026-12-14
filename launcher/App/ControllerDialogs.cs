namespace Quasar.Launcher;

internal sealed partial class LauncherWindow
{
    private void AddControllerPreset(ControllerKind kind)
    {
        RefreshDeviceSnapshot();
        var choices = connectedDevices.Where(device => device.Kind == kind).ToArray();
        if (choices.Length == 0)
        {
            if (kind == ControllerKind.Gamepad)
                SaveProfiles(profiles.Add(InputProfile.Gamepad()));
            else
                throw new InvalidOperationException("Connect a joystick to use the starter profile.");
            return;
        }
        var selected = choices.Length == 1 ? choices[0] : ChooseController(choices, "Choose the controller for this profile");
        if (selected is null)
            return;
        var preset = kind == ControllerKind.Gamepad ? InputProfile.Gamepad(selected.Id) : InputProfile.Joystick(selected.Id);
        if (!selected.Supports(preset.Bindings))
            throw new InvalidOperationException("This device does not provide all of the starter inputs. Use Change binding to assign its controls.");
        SaveProfiles(profiles.Add(preset with
        {
            Bindings = preset.Bindings.Select(binding => binding with { DeviceName = selected.Name }).ToArray()
        }));
    }

    private void ReassignDevice()
    {
        RefreshDeviceSnapshot();
        var missing = MissingDevices().ToArray();
        if (missing.Length == 0)
        {
            Notify("All saved devices for this profile are available.");
            return;
        }
        var requested = (bindings.SelectedItem as BindingItem)?.Value.Device;
        var source = missing.FirstOrDefault(group => group.Key == requested)
            ?? (missing.Length == 1 ? missing[0] : ChooseMissingDevice(missing));
        if (source is null)
            return;
        var targets = connectedDevices.Where(device => device.Supports(source)).ToArray();
        if (targets.Length == 0)
        {
            ReportError("No connected controller provides all the saved inputs for that device.",
                "Reconnect the saved controller or bind its actions individually.");
            return;
        }
        var replacement = ChooseController(targets, $"Replace {DeviceName(source.Key, source.First().DeviceName)}");
        if (replacement is null)
            return;
        RefreshDeviceSnapshot();
        SetProfile(ControllerReassignment.Replace(profile, source.Key, replacement.Id, connectedDevices));
        Notify("Device reassigned. Test the bindings and recalibrate its axes if needed.");
    }

    private IGrouping<string, Binding>? ChooseMissingDevice(IGrouping<string, Binding>[] missing)
    {
        using var dialog = SmallDialog("Choose a saved controller", 460, 195);
        var choices = new ComboBox { Width = 360, DropDownStyle = ComboBoxStyle.DropDownList, AccessibleName = "Unavailable controller" };
        foreach (var group in missing)
            choices.Items.Add($"{DeviceName(group.Key, group.First().DeviceName)} · {group.Count()} binding(s)");
        choices.SelectedIndex = 0;
        var accept = new CockpitButton { Text = "Next", DialogResult = DialogResult.OK, IsPrimary = true };
        var cancel = new CockpitButton { Text = "Cancel", DialogResult = DialogResult.Cancel };
        return ShowControllerDialog(dialog, accept, cancel, Caption("Choose which saved controller to replace."), choices)
            ? missing[choices.SelectedIndex] : null;
    }

    private ControllerDevice? ChooseController(ControllerDevice[] candidates, string title)
    {
        using var dialog = SmallDialog(title, 510, 255);
        var choices = new ComboBox { Width = 420, DropDownStyle = ComboBoxStyle.DropDownList, AccessibleName = "Connected controller" };
        choices.Items.AddRange(candidates);
        choices.SelectedIndex = 0;
        var hint = Caption("Select a controller and press Identify. Move one of its controls to confirm the selection.");
        var confirm = new CockpitButton { Text = "Use this controller", DialogResult = DialogResult.OK, IsPrimary = true, Enabled = false };
        var cancel = new CockpitButton { Text = "Cancel", DialogResult = DialogResult.Cancel };
        HashSet<string>? held = null;
        string? confirmed = null;
        var identify = Button("Identify", () =>
        {
            var device = (ControllerDevice)choices.SelectedItem!;
            RefreshDeviceSnapshot();
            held = ActiveControls(device.Id).ToHashSet(StringComparer.Ordinal);
            confirmed = null;
            confirm.Enabled = false;
            hint.Text = "Move a stick or press a button on the selected controller.";
        });
        choices.SelectedIndexChanged += (_, _) =>
        {
            held = null;
            confirmed = null;
            confirm.Enabled = false;
            hint.Text = "Press Identify to confirm which physical controller to use.";
        };
        using var timer = new System.Windows.Forms.Timer { Interval = 45 };
        timer.Tick += (_, _) =>
        {
            if (choices.SelectedItem is not ControllerDevice candidate)
                return;
            var connected = connectedDevices.Any(device => device.Id == candidate.Id);
            identify.Enabled = connected;
            if (!connected)
            {
                held = null;
                confirmed = null;
                hint.Text = "This controller disconnected. Select another controller or cancel.";
            }
            if (held is not null)
            {
                var active = ActiveControls(candidate.Id).ToArray();
                held.IntersectWith(active);
                if (active.Any(control => !held.Contains(control)))
                {
                    held = null;
                    confirmed = candidate.Id;
                    hint.Text = $"Input confirmed from {candidate.Name}.";
                }
            }
            confirm.Enabled = connected && confirmed == candidate.Id;
        };
        timer.Start();
        return ShowControllerDialog(dialog, confirm, cancel, choices, hint, identify)
            ? choices.SelectedItem as ControllerDevice : null;

        IEnumerable<string> ActiveControls(string id) => latest
            .Where(sample => sample.Device == id && Math.Abs(sample.Value) >= (sample.Axis ? 0.6 : 0.5))
            .Select(sample => sample.Control);
    }

    private void CalibrateBinding()
    {
        if (bindings.SelectedItem is not BindingItem item || SelectedAction is not { Kind: ActionKind.Axis or ActionKind.Pedal } action)
        {
            Notify("Select an assigned stick or pedal binding to calibrate.");
            return;
        }
        RefreshDeviceSnapshot();
        if (item.Value.Device is "key" or "mouse" || ReadAxis(item.Value) is null)
        {
            ReportError("A connected stick or pedal axis is required for guided calibration.",
                "Connect or reassign the controller, then select its stick or pedal binding.");
            return;
        }
        var capture = new GuidedCalibration(item.Value, action.Kind == ActionKind.Pedal);
        using var dialog = SmallDialog($"Calibrate {action.Label}", 475, 235);
        var instruction = Caption();
        var reading = Caption();
        var meter = new ProgressBar { Width = 390, Minimum = 0, Maximum = 200, AccessibleName = "Live calibration position" };
        var next = new CockpitButton { Text = "Capture center", IsPrimary = true, Enabled = false };
        var cancel = new CockpitButton { Text = "Cancel", DialogResult = DialogResult.Cancel };
        double? last = null;
        next.Click += (_, _) =>
        {
            if (capture.Result is not null && last is not null)
            {
                dialog.DialogResult = DialogResult.OK;
                return;
            }
            if (capture.CanContinue)
                capture.Continue();
            Refresh();
        };
        using var timer = new System.Windows.Forms.Timer { Interval = 50 };
        timer.Tick += (_, _) => Refresh();
        Refresh();
        timer.Start();
        if (!ShowControllerDialog(dialog, next, cancel, instruction, meter, reading) || capture.Result is not { } result)
        {
            capture.Cancel();
            Notify("Calibration canceled. The saved binding was kept.");
            return;
        }
        var updated = profile.Bindings.ToArray();
        updated[Array.IndexOf(updated, item.Value)] = result;
        SetProfile(profile with { Bindings = updated });
        Notify("Calibration saved. Test the range in Live input.");

        void Refresh()
        {
            last = ReadAxis(item.Value);
            capture.Sample(last);
            (instruction.Text, next.Text) = capture.Stage switch
            {
                CalibrationStage.CenterStick => ("Release the stick and let it sit at center.", "Capture center"),
                CalibrationStage.StickTravel => ("Move the stick all the way in both directions.", "Capture travel"),
                CalibrationStage.ReleasePedal => ("Release the pedal fully and hold it there.", "Capture released position"),
                CalibrationStage.PressPedal => ("Press the pedal fully and hold it there.", "Capture pressed position"),
                _ => ("Calibration captured. Save this binding or cancel to keep the previous values.", "Save calibration")
            };
            reading.Text = last is null ? "Input unavailable. Reconnect this controller to continue."
                : capture.CanContinue || capture.Result is not null ? "Input captured." : "Waiting for the requested position or travel…";
            meter.Value = (int)Math.Clamp(((last ?? 0) + 1) * 100, 0, 200);
            next.Enabled = last is not null && (capture.CanContinue || capture.Result is not null);
        }

        double? ReadAxis(Binding binding) => latest.FirstOrDefault(sample =>
            sample.Device == binding.Device && sample.Control == binding.Control && sample.Axis)?.Value;
    }

    private bool ShowControllerDialog(Form dialog, CockpitButton accept, CockpitButton cancel, params Control[] controls)
    {
        var layout = new SurfacePanel
        {
            Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown, WrapContents = false, Padding = new(18), AutoScroll = true
        };
        layout.Controls.AddRange(controls);
        layout.Controls.Add(Row(accept, cancel));
        layout.ClientSizeChanged += (_, _) => FitLabels(layout);
        dialog.Controls.Add(layout);
        dialog.AcceptButton = accept;
        dialog.CancelButton = cancel;
        CockpitTheme.Skin(dialog);
        return dialog.ShowDialog(this) == DialogResult.OK;
    }
}
