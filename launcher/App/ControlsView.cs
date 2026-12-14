namespace Quasar.Launcher;

internal sealed partial class LauncherWindow
{
    private readonly Label profileUse = Caption(), deviceList = Caption("Checking controllers…"), reportPreview = Caption(),
        bindingStatus = Caption(), inputPreview = Caption(), originalStatus = Caption(), selectedBindingDetail = Caption(),
        selectedInputPreview = Caption();
    private readonly TextBox profileName = new() { Width = 215, MaxLength = 80 };
    private readonly ComboBox profileChoice = new() { Width = 255, DropDownStyle = ComboBoxStyle.DropDownList };
    private readonly TextBox actionSearch = new() { Width = 210, PlaceholderText = "e.g. Hatch or Aim" };
    private readonly TreeView actions = new()
    {
        Width = 235, Height = 182, HideSelection = false, FullRowSelect = true, ShowNodeToolTips = true
    };
    private readonly ListBox bindings = new() { Width = 240, Height = 182, HorizontalScrollbar = true, IntegralHeight = false };
    private readonly CockpitButton reassign = new() { Text = "Reassign device…", Visible = false };
    private readonly AxisMeters axisMeters = new();
    private readonly System.Windows.Forms.Timer previewTimer = new() { Interval = 50 };
    private IInputSource? devices;
    private ControllerDevice[] connectedDevices = [];
    private OriginalInputStatus originalInput = OriginalInputStatus.Unchecked;
    private XidMapper? mapper;
    private InputSample[] latest = [];
    private HashSet<(string Device, string Control)>? captureBlocked;
    private string? captureDevice;
    private Binding? bindingToReplace;
    private InputProfile? displayedDeviceProfile;
    private bool selectingProfile;

    private CockpitAction? SelectedAction => actions.SelectedNode?.Tag as CockpitAction;

    private void BuildControls()
    {
        var panel = Page("Controls");
        panel.Controls.Add(PageTitle("Controls"));
        profileName.AccessibleName = "Active profile name";
        profileChoice.AccessibleName = "Switch input profile";
        actionSearch.AccessibleName = "Search cockpit actions";
        actions.AccessibleName = "Cockpit actions";
        bindings.AccessibleName = "Bindings for the selected cockpit action";
        reportPreview.Font = new("Consolas", 10);
        reportPreview.ForeColor = CockpitTheme.Ready;
        reassign.Click += (_, _) => Run(ReassignDevice);
        var profileCard = Module("Active profile", profileChoice, profileUse);
        profileCard.ClientSizeChanged += (_, _) => profileChoice.Width = Math.Clamp(
            profileCard.ClientSize.Width - profileCard.Padding.Horizontal - 8, 1, CockpitTheme.Logical(profileCard, 255));
        panel.Controls.Add(Split(54, profileCard, Module("Connected devices", deviceList, reassign), inlineWidth: 430));
        actions.AfterSelect += (_, _) =>
        {
            captureBlocked = null;
            RefreshBindings();
        };
        var bind = Button("Change binding", () => BeginCapture(replace: true));
        bind.IsPrimary = true;
        actionSearch.TextChanged += (_, _) => FilterActions();
        var lists = new TableLayoutPanel
        {
            ColumnCount = 2, RowCount = 1, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink,
            Margin = Padding.Empty
        };
        lists.ColumnStyles.Add(new(SizeType.Percent, 56));
        lists.ColumnStyles.Add(new(SizeType.Percent, 44));
        lists.Controls.Add(Stack("Cockpit actions", actions), 0, 0);
        lists.Controls.Add(Stack("Assigned inputs", bindings), 1, 0);
        var editor = Module("Bindings",
            Row(bind, Button("Calibrate…", CalibrateBinding)),
            Row(Caption("Search actions"), actionSearch),
            lists,
            selectedBindingDetail, selectedInputPreview, bindingStatus, Row(Button("Add input", () => BeginCapture(replace: false)),
                Button("Remove binding", RemoveBinding)));
        bindings.SelectedIndexChanged += (_, _) => selectedBindingDetail.Text =
            bindings.SelectedItem is BindingItem item ? item + (item.Missing ? " · Controller unavailable" : "") : "No input assigned";
        editor.ClientSizeChanged += (_, _) =>
        {
            int available = Math.Max(1, editor.ClientSize.Width - editor.Padding.Horizontal - 4);
            var listSize = new Size(available, 0);
            lists.MaximumSize = lists.MinimumSize = listSize;
            int first = (int)(available * 0.56);
            int gutter = CockpitTheme.Logical(editor, 13);
            actions.Width = Math.Max(1, first - gutter);
            bindings.Width = Math.Max(1, available - first - gutter);
            MeasureBindingWidth();
        };
        bindings.FontChanged += (_, _) => MeasureBindingWidth();
        bindings.DpiChangedAfterParent += (_, _) => MeasureBindingWidth();
        var live = Module("Live input", Caption("Move a stick or press a button."), axisMeters);
        live.ClientSizeChanged += (_, _) => axisMeters.Width = Math.Max(1, live.ClientSize.Width - live.Padding.Horizontal -
            CockpitTheme.Logical(live, 10));
        panel.Controls.Add(Split(61, editor, live, inlineWidth: 730));
        panel.Controls.Add(Advanced("Advanced", Heading("Profiles"),
            Row(profileName, Button("Rename", () => SetProfile(profile with { Name = profileName.Text.Trim() }))),
            Row(Button("Import…", ImportProfile), Button("Export…", ExportProfile)),
            Row(Button("Keyboard / mouse", () => SaveProfiles(profiles.Add(InputProfile.Keyboard()))),
                Button("Xbox defaults", () => AddControllerPreset(ControllerKind.Gamepad)),
                Button("Joystick starter", () => AddControllerPreset(ControllerKind.Joystick)),
                Button("New blank profile", () => SaveProfiles(profiles.Add(new(1, "Mixed devices", []))))),
            Heading("Controller reports"), originalStatus, inputPreview, reportPreview, Row(Button("Edit binding values…", EditBinding))));
        FilterActions();
        RefreshProfileChoices();
        profileChoice.SelectedIndexChanged += (_, _) =>
        {
            if (!selectingProfile && profileChoice.SelectedItem is ProfileChoice choice)
                Run(() => SaveProfiles(profiles.Select(choice.Value.Id)));
        };
        mapper = new(profile);
        previewTimer.Tick += (_, _) => Poll();
        tabs.SelectedIndexChanged += (_, _) =>
        {
            AcceptButton = tabs.SelectedIndex == 0 ? play : null;
            UpdatePreviewState();
            if (tabs.SelectedIndex == 3)
                RefreshUpdates();
            else if (tabs.SelectedIndex == 0 && !updateBusy && child is null)
                RefreshSetup();
        };
    }

    private void FilterActions()
    {
        var selected = SelectedAction?.Id;
        var query = actionSearch.Text.Trim();
        actions.BeginUpdate();
        try
        {
            actions.Nodes.Clear();
            TreeNode? first = null, restore = null;
            foreach (var group in Cockpit.Actions.GroupBy(Group))
            {
                var matching = group.Where(action => query.Length == 0 ||
                    group.Key.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                    action.Label.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                    action.Id.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
                if (matching.Length == 0)
                    continue;
                var section = actions.Nodes.Add(group.Key);
                foreach (var action in matching)
                {
                    var node = section.Nodes.Add(action.Label);
                    node.Tag = action;
                    node.ToolTipText = $"{action.Label} · {action.Kind}";
                    first ??= node;
                    if (action.Id == selected)
                        restore = node;
                }
                section.Expand();
            }
            actions.SelectedNode = restore ?? first;
        }
        finally { actions.EndUpdate(); }
        RefreshBindings();

        static string Group(CockpitAction action) => action.Kind switch
        {
            ActionKind.Axis => "Sticks and aiming",
            ActionKind.Pedal => "Pedals",
            ActionKind.Gear => "Gear lever",
            ActionKind.Tuner => "Tuner",
            ActionKind.Switch => "Maintained switches",
            _ when action.Id is "hatch" or "ignition" or "start" or "eject" => "Start and safety",
            _ when action.Id is "main" or "fire" or "lock" or "main-select" or "sub-select" or "magazine" => "Weapons",
            _ when action.Id.StartsWith("comm", StringComparison.Ordinal) => "Communications",
            _ => "Monitors and functions"
        };
    }

    private static FlowLayoutPanel Stack(string caption, Control control)
    {
        var stack = new FlowLayoutPanel
        {
            AutoSize = true, WrapContents = false, FlowDirection = FlowDirection.TopDown, Margin = Padding.Empty
        };
        stack.Controls.Add(Caption(caption));
        stack.Controls.Add(control);
        return stack;
    }

    private void UpdatePreviewState()
    {
        if (child is null && Visible && WindowState != FormWindowState.Minimized && tabs.SelectedIndex == 1)
        {
            previewTimer.Start();
            return;
        }
        previewTimer.Stop();
        if (captureBlocked is null)
            return;
        captureBlocked = null;
        bindingToReplace = null;
        RefreshBindings();
    }

    private void StopPreview()
    {
        previewTimer.Stop();
        devices?.Dispose();
        devices = null;
        connectedDevices = [];
        originalInput = OriginalInputStatus.Unchecked;
        latest = [];
        captureBlocked = null;
        mapper = new(profile);
        axisMeters.Reset();
    }

    private void BeginCapture(bool replace)
    {
        if (SelectedAction is null || RefreshDeviceSnapshot() is null)
            return;
        bindingToReplace = replace ? (bindings.SelectedItem as BindingItem)?.Value : null;
        ArmCapture();
    }

    private void ArmCapture(string? device = null)
    {
        captureDevice = device;
        captureBlocked = latest.Where(sample => Math.Abs(sample.Value) > 0.2)
            .Select(sample => (sample.Device, sample.Control)).ToHashSet();
        // Ignore the button used to arm capture until it is released.
        captureBlocked.Add(("mouse", "Left"));
        bindingStatus.Text = "Release any held controls. Press a button or move the stick. Esc cancels.";
    }

    private void Poll()
    {
        var frame = RefreshDeviceSnapshot();
        if (frame is null || mapper is null || tabs.SelectedTab?.Text != "Controls")
            return;
        if (inputPreview.Visible)
            inputPreview.Text = string.Join("   ", latest.Where(sample => Math.Abs(sample.Value) > 0.15).Take(5)
                .Select(sample => $"{DeviceName(sample.Device)} {sample.Control} {sample.Value:0.00}"));
        var report = mapper.Map(frame);
        axisMeters.UpdateReport(report);
        if (reportPreview.Visible)
            reportPreview.Text = $"XID preview\n{Convert.ToHexString(report.AsSpan(0, 13))}\n{Convert.ToHexString(report.AsSpan(13))}" +
                (SelectedAction is { } raw ? $"\n{raw.Label}   {PreviewValue(raw, report)}" : "");
        if (SelectedAction is { } selected)
            selectedInputPreview.Text = $"Live · {selected.Label} · {ReadablePosition(selected, report)}";
        else
            selectedInputPreview.Text = "";
        if (captureBlocked is null || SelectedAction is not { } action)
            return;
        if (!ContainsFocus || latest.Any(sample => sample.Device == "key" && sample.Control == "Escape"))
        {
            captureBlocked = null;
            RefreshBindings();
            return;
        }
        captureBlocked.RemoveWhere(key => !latest.Any(sample =>
            (sample.Device, sample.Control) == key && Math.Abs(sample.Value) > 0.2));
        var candidates = latest.Where(sample => Math.Abs(sample.Value) > (sample.Axis ? 0.65 : 0.5) &&
            (captureDevice is null || sample.Device == captureDevice) &&
            !captureBlocked.Contains((sample.Device, sample.Control))).ToArray();
        var responding = connectedDevices.Where(device => candidates.Any(sample => sample.Device == device.Id)).ToArray();
        if (responding.Length > 1)
        {
            captureBlocked = null;
            Run(() =>
            {
                var chosen = ChooseController(responding, "Multiple controller endpoints responded");
                if (chosen is not null)
                    ArmCapture(chosen.Id);
                else
                    RefreshBindings();
            });
            return;
        }
        var input = candidates.OrderBy(sample => sample.Device == "mouse" && sample.Axis).FirstOrDefault();
        if (input is null)
            return;
        captureBlocked = null;
        var direction = input.Axis && action.Kind != ActionKind.Axis ? Math.Sign(input.Value) : 0;
        var binding = new Binding(action.Id, input.Device, input.Control, Direction: direction,
            DeadZone: input.Axis ? 0.08 : 0, DeviceName: connectedDevices.FirstOrDefault(device => device.Id == input.Device)?.Name);
        var updated = profile.Bindings.ToList();
        int replace = bindingToReplace is null ? -1 : updated.IndexOf(bindingToReplace);
        if (replace >= 0)
            updated[replace] = binding;
        else
            updated.Add(binding);
        bindingToReplace = null;
        Run(() => SetProfile(profile with { Bindings = updated.ToArray() }));
    }

    private InputFrame? RefreshDeviceSnapshot()
    {
        if (child is { HasExited: false })
            return null;
        devices ??= createDevices();
        var frame = devices.Poll(ContainsFocus && tabs.SelectedTab?.Text == "Controls");
        latest = frame.Samples;
        var next = devices.Controllers.ToArray();
        bool changed = !connectedDevices.Select(device => (device.Id, device.Name, device.Persistent))
            .SequenceEqual(next.Select(device => (device.Id, device.Name, device.Persistent)));
        bool originalChanged = originalInput != devices.OriginalStatus;
        connectedDevices = next;
        originalInput = devices.OriginalStatus;
        if (changed || originalChanged || !ReferenceEquals(displayedDeviceProfile, profile))
        {
            displayedDeviceProfile = profile;
            bool missing = MissingDevices().Any();
            deviceList.Text = string.Join("\n", new[] { "Keyboard and mouse available" }
                .Concat(next.Length == 0 && originalInput.Connected != true
                    ? ["No controller connected"] : next.Select(device => $"Controller connected · {device.Name}"))
                .Concat(originalInput.Connected == true ? ["Original controller connected"] : [])
                .Concat(missing ? ["A saved controller is missing. Reconnect it or reassign its bindings."] : []));
            reassign.Visible = missing;
            originalStatus.Text = originalInput.Summary + (originalInput.Guidance is null ? "" : "\n" + originalInput.Guidance);
        }
        if (changed && captureBlocked is null)
            RefreshBindings();
        if (changed)
            RefreshControlsStep();
        return frame;
    }

    private IEnumerable<IGrouping<string, Binding>> MissingDevices() =>
        profile.Bindings.Where(binding => binding.Device is not ("key" or "mouse") &&
            !connectedDevices.Any(device => device.Id == binding.Device)).GroupBy(binding => binding.Device);

    private string SafeDeviceSummary() => $"Keyboard and mouse available; {connectedDevices.Length} additional input endpoint(s); " +
        $"{MissingDevices().Count()} unavailable saved assignment(s). Original controller: {originalInput.Summary.Replace("\n", "; ")}";

    private string DeviceName(string id, string? saved = null)
    {
        if (id == "key") return "Keyboard";
        if (id == "mouse") return "Mouse";
        return connectedDevices.FirstOrDefault(device => device.Id == id)?.Name ?? saved ??
            (id.StartsWith("xinput:", StringComparison.Ordinal) ? "Saved Xbox-compatible controller" : "Saved controller");
    }

    private static string PreviewValue(CockpitAction action, byte[] report) => action.Kind switch
    {
        ActionKind.Switch or ActionKind.Button => (report[action.Offset] & action.Value) != 0 ? "On" : "Off",
        ActionKind.Gear => unchecked((sbyte)report[25]) == action.Value ? "Selected" : "—",
        ActionKind.Tuner => report[24] == action.Value ? "Selected" : "—",
        ActionKind.Axis when action.Offset >= 12 =>
            System.Buffers.Binary.BinaryPrimitives.ReadInt16LittleEndian(report.AsSpan(action.Offset)).ToString(),
        _ => System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(report.AsSpan(action.Offset)).ToString()
    };

    private static string ReadablePosition(CockpitAction action, byte[] report) => action.Kind is ActionKind.Axis or ActionKind.Pedal
        ? $"{AxisMeters.Position(report, (action.Offset - 8) / 2)}%" : PreviewValue(action, report);

    private void SetProfile(InputProfile next) => SaveProfiles(profiles.Replace(next));

    private void SaveProfiles(ProfileLibrary next)
    {
        if (profileError is not null && File.Exists(profileCatalog))
            File.Copy(profileCatalog, profileCatalog + "." + Guid.NewGuid().ToString("N") + ".backup");
        Storage.Write(profileCatalog, next);
        profiles = next;
        profile = profiles.Active.Profile;
        profileError = null;
        captureBlocked = null;
        RefreshProfileChoices();
        mapper = new(profile);
        RefreshBindings();
        RefreshSetup();
    }

    private void RefreshProfileChoices()
    {
        selectingProfile = true;
        try
        {
            profileChoice.Items.Clear();
            foreach (var entry in profiles.Entries)
            {
                int index = profileChoice.Items.Add(new ProfileChoice(entry));
                if (entry.Id == profiles.Selected)
                    profileChoice.SelectedIndex = index;
            }
            profileName.Text = profile.Name;
            profileChoice.AccessibleDescription = profile.Name;
        }
        finally { selectingProfile = false; }
    }

    private sealed record ProfileChoice(NamedProfile Value)
    {
        public override string ToString() => Value.Profile.Name;
    }

    private void RefreshBindings()
    {
        var selected = (bindings.SelectedItem as BindingItem)?.Value;
        bindings.Items.Clear();
        if (SelectedAction is { } action)
            foreach (var binding in profile.Bindings.Where(binding => binding.Action == action.Id))
                bindings.Items.Add(new BindingItem(binding, DeviceName(binding.Device, binding.DeviceName),
                    binding.Device is not ("key" or "mouse") && !connectedDevices.Any(device => device.Id == binding.Device)));
        if (bindings.Items.Count > 0)
            bindings.SelectedIndex = Math.Max(0, bindings.Items.Cast<BindingItem>().ToList().FindIndex(item => item.Value == selected));
        MeasureBindingWidth();
        var conflicts = profile.Conflicts();
        bindingStatus.Text = conflicts.Length == 0 ? "No binding conflicts."
            : "Conflicting sources — " + string.Join(", ", conflicts);
        bindingStatus.ForeColor = conflicts.Length == 0 ? CockpitTheme.Ready : CockpitTheme.Alert;
    }

    private void MeasureBindingWidth() => bindings.HorizontalExtent = bindings.Items.Cast<BindingItem>()
        .Select(item => TextRenderer.MeasureText(item.ToString(), bindings.Font).Width + CockpitTheme.Logical(bindings, 16))
        .DefaultIfEmpty(0).Max();

    private sealed record BindingItem(Binding Value, string Name, bool Missing)
    {
        public override string ToString() =>
            $"{Name}  •  {Value.Control}" +
            (Value.Direction == 0 ? "" : Value.Direction < 0 ? " −" : " +") +
            (Value.Invert ? "  •  inverted" : "") + (Value.Maintained ? "  •  maintained" : "");
    }

    private void RemoveBinding()
    {
        if (bindings.SelectedItem is BindingItem item)
        {
            var list = profile.Bindings.ToList();
            list.Remove(item.Value);
            SetProfile(profile with { Bindings = list.ToArray() });
        }
    }

    private void EditBinding()
    {
        if (bindings.SelectedItem is not BindingItem item || SelectedAction is not { } action)
            return;
        var current = item.Value;
        using var dialog = SmallDialog($"Binding for {action.Label}", 430, 365);
        var layout = new SurfacePanel
        {
            Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown, Padding = new(17), WrapContents = false,
            AutoScroll = true
        };
        var invert = new CheckBox { Text = "Invert axis", Checked = current.Invert, AutoSize = true };
        var maintained = new CheckBox
        {
            Text = "Physical maintained position", Checked = current.Maintained, AutoSize = true,
            Enabled = action.Kind is ActionKind.Switch or ActionKind.Gear or ActionKind.Tuner
        };
        var direction = Number(current.Direction, -1, 1);
        var minimum = Number((decimal)current.Minimum, -1, 1, 2);
        var center = Number((decimal)current.Center, -1, 1, 2);
        var maximum = Number((decimal)current.Maximum, -1, 1, 2);
        var deadzone = Number((decimal)current.DeadZone, 0, 0.99m, 2);
        layout.Controls.AddRange([Caption(item.ToString()), invert, maintained,
            Row(Caption("Direction (−1, 0 or +1)"), direction), Row(Caption("Dead zone"), deadzone),
            Row(Caption("Calibration minimum"), minimum), Row(Caption("Calibration center"), center),
            Row(Caption("Calibration maximum"), maximum)]);
        var save = new CockpitButton { Text = "Save binding", DialogResult = DialogResult.OK, IsPrimary = true };
        var cancel = new CockpitButton { Text = "Cancel", DialogResult = DialogResult.Cancel };
        layout.Controls.Add(Row(save, cancel));
        dialog.AcceptButton = save;
        dialog.CancelButton = cancel;
        dialog.Controls.Add(layout);
        CockpitTheme.Skin(dialog);
        if (dialog.ShowDialog(this) != DialogResult.OK)
            return;
        var list = profile.Bindings.ToList();
        list[list.IndexOf(current)] = current with
        {
            Direction = (int)direction.Value, Invert = invert.Checked, Maintained = maintained.Checked,
            Minimum = (double)minimum.Value, Center = (double)center.Value,
            Maximum = (double)maximum.Value, DeadZone = (double)deadzone.Value,
            Pedal = (int)direction.Value == current.Direction && invert.Checked == current.Invert &&
                (double)minimum.Value == current.Minimum && (double)center.Value == current.Center &&
                (double)maximum.Value == current.Maximum ? current.Pedal : null
        };
        SetProfile(profile with { Bindings = list.ToArray() });
    }

    private void ImportProfile()
    {
        using var picker = new OpenFileDialog { Filter = "Quasar input profiles (*.json)|*.json" };
        if (picker.ShowDialog(this) == DialogResult.OK)
            SaveProfiles(profiles.Add(InputProfile.Load(picker.FileName)));
    }

    private void ExportProfile()
    {
        using var picker = new SaveFileDialog { Filter = "Quasar input profiles (*.json)|*.json", DefaultExt = "json" };
        if (picker.ShowDialog(this) == DialogResult.OK)
            Storage.Write(picker.FileName, profile.Validate());
    }

    private static NumericUpDown Number(decimal value, decimal min, decimal max, int decimals = 0) => new()
    {
        Minimum = min, Maximum = max, Value = value, DecimalPlaces = decimals,
        Increment = decimals > 0 ? 0.01m : 1, Width = 90
    };
}
