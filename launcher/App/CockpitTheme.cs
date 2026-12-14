using System.ComponentModel;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace Quasar.Launcher;

internal static class CockpitTheme
{
    [ThreadStatic] internal static bool ForceHighContrast;
    private static bool transparency = ReadTransparency();
    private static bool systemHighContrast = SystemInformation.HighContrast;
    public static bool HighContrast => ForceHighContrast || systemHighContrast;
    public static bool Glass => !HighContrast && transparency;
    public static Color Background => HighContrast ? SystemColors.Window : Color.FromArgb(19, 21, 25);
    public static Color Panel => HighContrast ? SystemColors.Window : Color.FromArgb(35, 39, 45);
    public static Color Field => HighContrast ? SystemColors.Window : Color.FromArgb(25, 28, 34);
    public static Color Rule => HighContrast ? SystemColors.WindowText : Color.FromArgb(69, 75, 84);
    public static Color Text => HighContrast ? SystemColors.WindowText : Color.FromArgb(238, 241, 235);
    public static Color Muted => HighContrast ? SystemColors.WindowText : Color.FromArgb(185, 192, 202);
    public static Color Amber => HighContrast ? SystemColors.Highlight : Color.FromArgb(241, 184, 104);
    public static Color Alert => HighContrast ? SystemColors.WindowText : Color.FromArgb(231, 194, 176);
    public static Color Ready => HighContrast ? SystemColors.WindowText : Color.FromArgb(181, 213, 171);
    public static int Logical(Control control, int pixels) =>
        (int)Math.Round(pixels * ((control.FindForm() as LauncherWindow)?.FixtureDpi ?? control.DeviceDpi) / 96.0);

    public static bool ReloadPreferences()
    {
        bool previousTransparency = transparency;
        bool previousContrast = systemHighContrast;
        transparency = ReadTransparency();
        systemHighContrast = SystemInformation.HighContrast;
        return previousTransparency != transparency || previousContrast != systemHighContrast;
    }

    private static bool ReadTransparency() => Registry.GetValue(
        @"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "EnableTransparency", 1) is not 0;

    public static void StyleWindowFrame(IntPtr handle, bool dialog = false)
    {
        if (!OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22000))
            return;
        const int darkMode = 20;
        const int captionColor = 35;
        const int textColor = 36;
        const int systemBackdrop = 38;
        int enabled = HighContrast ? 0 : 1;
        bool nativeGlass = Glass && OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22621);
        int caption = nativeGlass || HighContrast ? -1 : ColorTranslator.ToWin32(Field);
        int text = HighContrast ? -1 : ColorTranslator.ToWin32(Text);
        DwmSetWindowAttribute(handle, darkMode, in enabled, sizeof(int));
        DwmSetWindowAttribute(handle, captionColor, in caption, sizeof(int));
        DwmSetWindowAttribute(handle, textColor, in text, sizeof(int));
        if (OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22621))
        {
            int material = nativeGlass ? (dialog ? 3 : 2) : 1;
            DwmSetWindowAttribute(handle, systemBackdrop, in material, sizeof(int));
        }
    }

    private static Bitmap? artwork;
    private static string? glyphFont;

    /// <summary>The embedded original hangar illustration, decoded once and shared by every surface that shows it.</summary>
    internal static Bitmap Artwork
    {
        get
        {
            if (artwork is null)
            {
                using var stream = typeof(CockpitTheme).Assembly.GetManifestResourceStream("Quasar.HangarWalker")!;
                using var decoded = new Bitmap(stream);
                artwork = new Bitmap(decoded);
            }
            return artwork;
        }
    }

    /// <summary>Windows 11 ships Segoe Fluent Icons; Windows 10 ships Segoe MDL2 Assets. Both share these code points.</summary>
    internal static string GlyphFont => glyphFont ??= FindGlyphFont();

    private static string FindGlyphFont()
    {
        using var fonts = new System.Drawing.Text.InstalledFontCollection();
        return fonts.Families.Any(family => family.Name == "Segoe Fluent Icons") ? "Segoe Fluent Icons" : "Segoe MDL2 Assets";
    }

    /// <summary>Draws an image scaled to cover the target while keeping its aspect ratio. Excess is cropped evenly.</summary>
    internal static void DrawCover(System.Drawing.Graphics graphics, Image image, Rectangle target, float focusX = 0.5f)
    {
        if (target.Width <= 0 || target.Height <= 0)
            return;
        float scale = Math.Max(target.Width / (float)image.Width, target.Height / (float)image.Height);
        float sourceWidth = target.Width / scale, sourceHeight = target.Height / scale;
        var source = new RectangleF((image.Width - sourceWidth) * focusX, (image.Height - sourceHeight) / 2, sourceWidth, sourceHeight);
        var mode = graphics.InterpolationMode;
        graphics.InterpolationMode = InterpolationMode.HighQualityBicubic;
        graphics.DrawImage(image, target, source, GraphicsUnit.Pixel);
        graphics.InterpolationMode = mode;
    }

    internal static GraphicsPath Rounded(Rectangle bounds, int radius)
    {
        var path = new GraphicsPath();
        radius = Math.Max(0, Math.Min(radius, Math.Min(bounds.Width, bounds.Height)));
        if (radius == 0)
            path.AddRectangle(bounds);
        else
            path.AddRoundedRectangle(bounds, new Size(radius, radius));
        return path;
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr window, int attribute, in int value, int size);

    public static void Skin(Control parent, bool initialize = true)
    {
        foreach (Control control in parent.Controls)
        {
            if (!initialize)
                control.ResetForeColor();
            switch (control)
            {
                case CockpitPages pages:
                    pages.BackColor = Background;
                    foreach (var page in pages.TabPages)
                        page.BackColor = Background;
                    break;
                case SurfacePanel surface:
                    surface.ApplyPalette();
                    break;
                case CockpitHeader header:
                    header.BackColor = Field;
                    break;
                case CockpitButton button:
                    if (initialize) button.ApplyStyle();
                    button.ApplyPalette();
                    break;
                case TextBox textBox:
                    textBox.BackColor = Field;
                    textBox.ForeColor = Text;
                    textBox.BorderStyle = BorderStyle.FixedSingle;
                    break;
                case ListBox list:
                    list.BackColor = Field;
                    list.ForeColor = Text;
                    list.BorderStyle = BorderStyle.FixedSingle;
                    list.DrawMode = HighContrast ? DrawMode.Normal : DrawMode.OwnerDrawFixed;
                    if (initialize)
                    {
                        list.FontChanged += (_, _) => SizeBindingRows(list);
                        list.HandleCreated += (_, _) => SizeBindingRows(list);
                        list.DpiChangedAfterParent += (_, _) => SizeBindingRows(list);
                        list.DrawItem += DrawListItem;
                    }
                    SizeBindingRows(list);
                    break;
                case ComboBox combo:
                    combo.BackColor = Field;
                    combo.ForeColor = Text;
                    combo.FlatStyle = HighContrast ? FlatStyle.System : FlatStyle.Flat;
                    if (combo.DropDownStyle == ComboBoxStyle.DropDownList)
                    {
                        combo.DrawMode = HighContrast ? DrawMode.Normal : DrawMode.OwnerDrawFixed;
                        if (initialize)
                        {
                            combo.DrawItem += DrawComboItem;
                            combo.FontChanged += (_, _) => SizeComboRows(combo);
                            combo.DpiChangedAfterParent += (_, _) => SizeComboRows(combo);
                        }
                        SizeComboRows(combo);
                    }
                    break;
                case TreeView tree:
                    tree.BackColor = Field;
                    tree.ForeColor = Text;
                    tree.LineColor = Rule;
                    tree.ShowLines = HighContrast;
                    tree.ItemHeight = Math.Max(tree.Font.Height, TextRenderer.MeasureText("Hg", tree.Font).Height) +
                        Logical(tree, HighContrast ? 2 : 8);
                    break;
                case NumericUpDown:
                    control.BackColor = Field;
                    control.ForeColor = Text;
                    break;
                case CheckBox checkbox:
                    checkbox.BackColor = Panel;
                    checkbox.ForeColor = Text;
                    checkbox.Padding = new(3, 4, 3, 4);
                    break;
                case Label label when !initialize:
                    label.ForeColor = Text;
                    break;
            }
            Skin(control, initialize);
        }
    }

    private static void SizeBindingRows(ListBox list)
    {
        int textHeight = TextRenderer.MeasureText("Hg", list.Font, Size.Empty, TextFormatFlags.SingleLine).Height;
        if (list.DrawMode != DrawMode.Normal)
            list.ItemHeight = Math.Max(list.Font.Height, textHeight) + Logical(list, 9);
    }

    private static void SizeComboRows(ComboBox combo)
    {
        if (combo.DrawMode != DrawMode.Normal)
            combo.ItemHeight = Math.Max(combo.Font.Height, TextRenderer.MeasureText("Hg", combo.Font).Height) + Logical(combo, 5);
    }

    private static void DrawComboItem(object? sender, DrawItemEventArgs e)
    {
        if (sender is not ComboBox combo || e.Index < 0 || e.Index >= combo.Items.Count)
            return;
        DrawRow(e, combo, combo.GetItemText(combo.Items[e.Index]) ?? "", combo.Font, ellipsis: true);
    }

    private static void DrawListItem(object? sender, DrawItemEventArgs e)
    {
        if (sender is not ListBox list || e.Index < 0 || e.Index >= list.Items.Count)
            return;
        DrawRow(e, list, list.GetItemText(list.Items[e.Index]) ?? "", list.Font, ellipsis: false);
    }

    private static void DrawRow(DrawItemEventArgs e, Control control, string text, Font font, bool ellipsis)
    {
        bool selected = e.State.HasFlag(DrawItemState.Selected);
        var color = selected ? Color.FromArgb(63, 54, 41) : Field;
        using var fill = new SolidBrush(color);
        e.Graphics.FillRectangle(fill, e.Bounds);
        var flags = TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix;
        TextRenderer.DrawText(e.Graphics, text, font, Rectangle.Inflate(e.Bounds, -Logical(control, 7), 0),
            selected ? Amber : control.Enabled ? Text : Muted, flags | (ellipsis ? TextFormatFlags.EndEllipsis : 0));
        if (e.State.HasFlag(DrawItemState.Focus))
            ControlPaint.DrawFocusRectangle(e.Graphics, e.Bounds, Text, color);
    }


}

internal sealed class CockpitButton : Button
{
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal bool IsPrimary { get; set; }
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal bool IsNavigation { get; init; }
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal bool Active { get; set; }
    /// <summary>Optional Segoe icon code point drawn before a navigation label.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal string? Glyph { get; init; }
    private bool hovered;
    private bool pressed;

    public void ApplyStyle()
    {
        FlatStyle = FlatStyle.Flat;
        Font = new("Segoe UI Semibold", IsPrimary ? 12 : 10.5f);
        AutoSize = !IsNavigation;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;
        MinimumSize = Size.Empty;
        if (IsNavigation)
            Margin = new(0, 0, 0, 5);
    }

    internal void ApplyPalette()
    {
        BackColor = !CockpitTheme.HighContrast ? (IsNavigation ? CockpitTheme.Field : Color.FromArgb(46, 51, 59)) : Active ? SystemColors.Highlight : SystemColors.Control;
        ForeColor = !CockpitTheme.HighContrast ? CockpitTheme.Text : Active ? SystemColors.HighlightText : SystemColors.ControlText;
    }

    public override Size GetPreferredSize(Size proposedSize)
    {
        if (IsNavigation)
            return base.GetPreferredSize(proposedSize);
        var text = TextRenderer.MeasureText(Text, Font, Size.Empty, TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
        return new(
            Math.Max(CockpitTheme.Logical(this, IsPrimary ? 132 : 55), text.Width + CockpitTheme.Logical(this, IsPrimary ? 30 : 18)),
            Math.Max(CockpitTheme.Logical(this, IsPrimary ? 46 : 36), text.Height + CockpitTheme.Logical(this, 12)));
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        if (CockpitTheme.HighContrast)
        {
            base.OnPaint(e);
            return;
        }

        if (Width < 2 || Height < 2)
            return;
        bool amber = IsPrimary && Enabled;
        var fill = amber ? (pressed ? Color.FromArgb(224, 158, 73) : hovered ? Color.FromArgb(249, 196, 124) : CockpitTheme.Amber)
            : IsNavigation && Active ? Color.FromArgb(52, 46, 38) : hovered && Enabled ? Color.FromArgb(56, 62, 72)
            : IsNavigation ? CockpitTheme.Field : BackColor;
        var ink = amber ? Color.FromArgb(34, 25, 18) : Active ? CockpitTheme.Amber : Enabled ? CockpitTheme.Text : CockpitTheme.Muted;
        e.Graphics.Clear(Parent?.BackColor ?? BackColor);
        e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
        using var shape = CockpitTheme.Rounded(new Rectangle(0, 0, Width - 1, Height - 1), CockpitTheme.Logical(this, 8));
        if (amber)
        {
            // A slight vertical falloff gives the primary action some depth without a heavy bevel.
            using var gradient = new LinearGradientBrush(ClientRectangle, ControlPaint.Light(fill, 0.08f), fill, LinearGradientMode.Vertical);
            e.Graphics.FillPath(gradient, shape);
        }
        else if (!IsNavigation || Active || hovered)
        {
            using var background = new SolidBrush(fill);
            e.Graphics.FillPath(background, shape);
        }
        if (Focused && ShowFocusCues)
        {
            using var focus = new Pen(Color.White, CockpitTheme.Logical(this, 2));
            e.Graphics.DrawPath(focus, shape);
        }
        else if (!IsNavigation)
        {
            using var edge = new Pen(amber ? Color.FromArgb(255, 211, 150) : Color.FromArgb(78, 85, 96));
            e.Graphics.DrawPath(edge, shape);
        }
        if (IsNavigation && Active)
        {
            // Amber indicator rail on the active view, the same cue a cockpit selector light gives.
            int bar = CockpitTheme.Logical(this, 3);
            int inset = Height / 4;
            using var marker = CockpitTheme.Rounded(new Rectangle(CockpitTheme.Logical(this, 4), inset, bar, Height - inset * 2), bar);
            using var amberBrush = new SolidBrush(CockpitTheme.Amber);
            e.Graphics.FillPath(amberBrush, marker);
        }

        int textLeft = 0;
        if (IsNavigation)
        {
            textLeft = CockpitTheme.Logical(this, 16);
            if (Glyph is not null)
            {
                using var glyphFont = new Font(CockpitTheme.GlyphFont, Font.SizeInPoints * 1.05f, GraphicsUnit.Point);
                var glyphBox = new Rectangle(textLeft, 0, CockpitTheme.Logical(this, 22), Height);
                TextRenderer.DrawText(e.Graphics, Glyph, glyphFont, glyphBox, Active ? CockpitTheme.Amber : CockpitTheme.Muted,
                    TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding);
                textLeft = glyphBox.Right + CockpitTheme.Logical(this, 11);
            }
        }
        var label = new Rectangle(textLeft, 0, Math.Max(0, Width - textLeft), Height);
        TextRenderer.DrawText(e.Graphics, Text, Font, label, ink, TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix |
            TextFormatFlags.EndEllipsis | (IsNavigation ? TextFormatFlags.Left : TextFormatFlags.HorizontalCenter));
    }

    protected override void OnMouseEnter(EventArgs e) { hovered = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { hovered = pressed = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnMouseDown(MouseEventArgs e) { pressed = e.Button == MouseButtons.Left; Invalidate(); base.OnMouseDown(e); }
    protected override void OnMouseUp(MouseEventArgs e) { pressed = false; Invalidate(); base.OnMouseUp(e); }
}

internal sealed class CockpitCheckBox : CheckBox
{
    public CockpitCheckBox() => BackColor = CockpitTheme.Panel;

    public override Size GetPreferredSize(Size proposedSize)
    {
        if (CockpitTheme.HighContrast)
            return base.GetPreferredSize(proposedSize);
        var text = TextRenderer.MeasureText(Text, Font, Size.Empty, TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
        return new(text.Width + Padding.Horizontal + CockpitTheme.Logical(this, 23),
            Math.Max(text.Height, CockpitTheme.Logical(this, 13)) + Padding.Vertical);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        if (CockpitTheme.HighContrast)
        {
            base.OnPaint(e);
            return;
        }
        var ink = Enabled ? CockpitTheme.Text : Color.FromArgb(148, 159, 152);
        int size = CockpitTheme.Logical(this, 13);
        var box = new Rectangle(Padding.Left + 1, (Height - size) / 2, size, size);
        using var mark = new Pen(Enabled && Checked ? CockpitTheme.Amber : ink);
        e.Graphics.DrawRectangle(mark, box);
        if (Checked)
        {
            mark.Width = CockpitTheme.Logical(this, 2);
            e.Graphics.DrawLines(mark, (Point[])[new(box.Left + size / 5, box.Top + size / 2),
                new(box.Left + size / 2, box.Bottom - size / 5), new(box.Right - size / 6, box.Top + size / 4)]);
        }
        int start = box.Right + CockpitTheme.Logical(this, 6);
        var label = new Rectangle(start, 0, Math.Max(0, Width - start), Height);
        TextRenderer.DrawText(e.Graphics, Text, Font, label, ink,
            TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
        if (Focused && ShowFocusCues)
            ControlPaint.DrawFocusRectangle(e.Graphics, Rectangle.Inflate(label, -1, -2), ink, CockpitTheme.Panel);
    }
}

internal sealed class CockpitPages : UserControl
{
    private readonly SurfacePanel navigation = new()
    {
        Dock = DockStyle.Left, Width = 190, Padding = new(18, 20, 16, 0),
        FlowDirection = FlowDirection.TopDown, WrapContents = false,
        Rail = true, AccessibleName = "Launcher views"
    };
    private readonly Panel content = new() { Dock = DockStyle.Fill };
    private readonly List<Panel> panels = new();
    private readonly List<CockpitButton> buttons = new();
    private int selected = -1;
    public IReadOnlyList<Panel> TabPages => panels;
    public Panel? SelectedTab => selected < 0 ? null : panels[selected];
    public event EventHandler? SelectedIndexChanged;

    public CockpitPages()
    {
        BackColor = CockpitTheme.Background;
        Dock = DockStyle.Fill;
        TabStop = false;
        Controls.Add(content);
        Controls.Add(navigation);
        navigation.Controls.Add(new CockpitHeader());
        navigation.Layout += (_, _) =>
        {
            foreach (var button in buttons)
                button.Size = new(Math.Max(1, navigation.ClientSize.Width - navigation.Padding.Horizontal),
                    CockpitTheme.Logical(this, 43));
        };
    }

    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal int SelectedIndex
    {
        get => selected;
        set
        {
            if (value < 0 || value >= panels.Count)
                throw new ArgumentOutOfRangeException(nameof(value));
            if (value == selected)
                return;
            if (selected >= 0)
            {
                panels[selected].Hide();
                MarkButton(buttons[selected], false);
            }
            selected = value;
            panels[selected].Show();
            panels[selected].BringToFront();
            MarkButton(buttons[selected], true);
            SelectedIndexChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    public void Add(string label, Panel page, string? glyph = null)
    {
        int index = panels.Count;
        var button = new CockpitButton
        {
            Text = label, Width = 119, Height = 46, IsNavigation = true, AccessibleRole = AccessibleRole.PageTab, Glyph = glyph
        };
        button.Click += (_, _) => SelectedIndex = index;
        buttons.Add(button);
        navigation.Controls.Add(button);
        page.Text = label;
        page.Dock = DockStyle.Fill;
        page.Hide();
        panels.Add(page);
        content.Controls.Add(page);
        if (selected < 0)
            SelectedIndex = 0;
    }

    protected override void OnLayout(LayoutEventArgs e)
    {
        navigation.Width = CockpitTheme.Logical(this, Width < CockpitTheme.Logical(this, 820) ? 167 : 184);
        base.OnLayout(e);
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
    {
        if (panels.Count > 1 && (keyData == (Keys.Control | Keys.Tab) || keyData == (Keys.Control | Keys.Shift | Keys.Tab)))
        {
            int direction = keyData.HasFlag(Keys.Shift) ? -1 : 1;
            SelectedIndex = (SelectedIndex + direction + panels.Count) % panels.Count;
            buttons[SelectedIndex].Focus();
            return true;
        }
        return base.ProcessCmdKey(ref msg, keyData);
    }

    private static void MarkButton(CockpitButton button, bool active)
    {
        button.Active = active;
        button.AccessibleDescription = active ? "Current view" : null;
        button.ApplyPalette();
        button.Invalidate();
    }
}

internal sealed class ResponsiveSplit : TableLayoutPanel
{
    private readonly float leftShare;
    private readonly int inlineWidth;
    private readonly Control left, right;
    private bool? stacked;

    public ResponsiveSplit(float leftShare, Control left, Control right, int inlineWidth)
    {
        this.leftShare = leftShare;
        this.inlineWidth = inlineWidth;
        this.left = left;
        this.right = right;
        AutoSize = true;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;
        Margin = new(0, 0, 0, 12);
        left.Dock = right.Dock = DockStyle.Fill;
        Controls.Add(left);
        Controls.Add(right);
        Arrange(1000);
    }

    internal void Arrange(int available)
    {
        var next = available < CockpitTheme.Logical(this, inlineWidth);
        if (stacked == next)
            return;
        stacked = next;
        SuspendLayout();
        try
        {
            var gap = CockpitTheme.Logical(this, 12);
            ColumnStyles.Clear();
            RowStyles.Clear();
            SetCellPosition(left, new(0, 0));
            SetCellPosition(right, next ? new(0, 1) : new(1, 0));
            ColumnCount = next ? 1 : 2;
            RowCount = next ? 2 : 1;
            ColumnStyles.Add(new(SizeType.Percent, next ? 100 : leftShare));
            if (!next)
                ColumnStyles.Add(new(SizeType.Percent, 100 - leftShare));
            left.Margin = next ? new(0, 0, 0, gap) : new(0, 0, gap, 0);
            right.Margin = Padding.Empty;
        }
        finally { ResumeLayout(false); }
    }
}
internal class SurfacePanel : FlowLayoutPanel
{
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] internal bool Hero { get; init; }
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] internal bool Rail { get; init; }
    /// <summary>Panels drawn as cards get rounded corners. Rails, dialogs and high contrast stay square.</summary>
    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] internal bool Card { get; init; }

    /// <summary>Horizontal space reserved for the hero artwork. Text to its left wraps before reaching it.</summary>
    internal int ArtworkSpace => Hero && !CockpitTheme.HighContrast && Width >= CockpitTheme.Logical(this, 660)
        ? Math.Max(CockpitTheme.Logical(this, 295), Width * 2 / 5) : 0;

    private bool Rounded => Card && !CockpitTheme.HighContrast;
    private int Radius => CockpitTheme.Logical(this, 12);

    public SurfacePanel()
    {
        SetStyle(ControlStyles.ApplyThemingImplicitly, true);
        BackColor = CockpitTheme.Panel;
        DoubleBuffered = true;
        ResizeRedraw = true;
    }

    internal void ApplyPalette() => BackColor = Rail ? CockpitTheme.Field : Hero && !CockpitTheme.HighContrast
        ? Color.FromArgb(30, 34, 40) : CockpitTheme.Panel;

    protected override void OnPaintBackground(PaintEventArgs e)
    {
        if (!Rounded || Width < 3 || Height < 3)
        {
            base.OnPaintBackground(e);
            return;
        }
        // Corners show the page behind the card; the card itself is filled inside a rounded outline.
        e.Graphics.Clear(Parent?.BackColor ?? CockpitTheme.Background);
        e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
        using var shape = CockpitTheme.Rounded(new Rectangle(0, 0, Width - 1, Height - 1), Radius);
        using var fill = new SolidBrush(BackColor);
        e.Graphics.FillPath(fill, shape);
        if (ArtworkSpace > 0)
            PaintArtwork(e.Graphics, shape);
    }

    private void PaintArtwork(System.Drawing.Graphics graphics, GraphicsPath shape)
    {
        int artWidth = Math.Min(Width * 3 / 5, Width - CockpitTheme.Logical(this, 120));
        var art = new Rectangle(Width - artWidth, 0, artWidth, Height);
        var state = graphics.Save();
        graphics.SetClip(shape);
        CockpitTheme.DrawCover(graphics, CockpitTheme.Artwork, art, focusX: 0.55f);
        // Fade the illustration into the card so the title reads as if it stands in the hangar.
        int fadeWidth = Math.Max(1, artWidth * 11 / 20);
        var fade = new Rectangle(art.X - 1, 0, fadeWidth + 1, Height);
        using (var blend = new LinearGradientBrush(fade, BackColor, Color.FromArgb(0, BackColor), LinearGradientMode.Horizontal))
            graphics.FillRectangle(blend, fade);
        int shadeTop = Height * 3 / 5;
        var shade = new Rectangle(art.X, shadeTop - 1, artWidth, Height - shadeTop + 1);
        using (var floor = new LinearGradientBrush(shade, Color.FromArgb(0, BackColor), Color.FromArgb(150, BackColor), LinearGradientMode.Vertical))
            graphics.FillRectangle(floor, shade);
        graphics.Restore(state);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        if (Width < 3 || Height < 3)
            return;
        var bounds = new Rectangle(0, 0, Width - 1, Height - 1);
        if (Rail)
        {
            using var rule = new Pen(CockpitTheme.Rule);
            e.Graphics.DrawLine(rule, bounds.Right, 0, bounds.Right, Height);
        }
        else if (Rounded)
        {
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using var shape = CockpitTheme.Rounded(bounds, Radius);
            using var rule = new Pen(Hero ? Color.FromArgb(84, 76, 62) : Color.FromArgb(52, 58, 66));
            e.Graphics.DrawPath(rule, shape);
            if (Hero && CockpitTheme.Glass)
            {
                // A faint top highlight reads as glass over the hangar scene when Windows transparency is on.
                var strip = new Rectangle(1, 1, Width - 2, CockpitTheme.Logical(this, 6));
                using var sheen = new LinearGradientBrush(strip, Color.FromArgb(22, Color.White), Color.FromArgb(0, Color.White),
                    LinearGradientMode.Vertical);
                var state = e.Graphics.Save();
                e.Graphics.SetClip(shape);
                e.Graphics.FillRectangle(sheen, strip);
                e.Graphics.Restore(state);
            }
        }
        else
        {
            using var rule = new Pen(CockpitTheme.Rule);
            e.Graphics.DrawRectangle(rule, bounds);
        }

        if (Rail && CockpitTheme.Glass)
        {
            var strip = new Rectangle(Width - CockpitTheme.Logical(this, 9), 0, CockpitTheme.Logical(this, 8), Height);
            if (strip.Width > 0 && strip.IntersectsWith(e.ClipRectangle))
            {
                using var sheen = new LinearGradientBrush(strip, Color.FromArgb(0, Color.White), Color.FromArgb(18, Color.White),
                    LinearGradientMode.Horizontal);
                e.Graphics.FillRectangle(sheen, strip);
            }
        }
    }

    public override Size GetPreferredSize(Size proposedSize)
    {
        var size = base.GetPreferredSize(proposedSize);
        // Give the hero enough height to show the hangar scene when the art is visible.
        if (ArtworkSpace > 0)
            size.Height = Math.Max(size.Height, CockpitTheme.Logical(this, 248));
        return size;
    }
}

internal sealed class ModulePanel : SurfacePanel
{
    public ModulePanel()
    {
        Card = true;
        AutoSize = true;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;
        FlowDirection = FlowDirection.TopDown;
        WrapContents = false;
        Padding = new(19, 15, 19, 18);
        Margin = new(0, 0, 0, 13);
    }
}

internal sealed class CockpitHeader : FlowLayoutPanel
{
    public CockpitHeader()
    {
        AutoSize = true;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;
        WrapContents = false;
        FlowDirection = FlowDirection.TopDown;
        Margin = new(10, 0, 0, 23);
        BackColor = CockpitTheme.Field;
        using var icon = QuasarMark.LoadIcon();
        var mark = new PictureBox
        {
            Image = icon.ToBitmap(), Size = new(37, 37), SizeMode = PictureBoxSizeMode.Zoom,
            Margin = new(0, 0, 0, 7), AccessibleRole = AccessibleRole.Graphic, AccessibleName = "Quasar mark"
        };
        mark.Disposed += (_, _) => mark.Image?.Dispose();
        Controls.Add(mark);
        Controls.Add(new Label
        {
            Text = "Project Quasar", AutoSize = true, Margin = Padding.Empty,
            Font = new("Segoe UI Semibold", 13), ForeColor = CockpitTheme.Text
        });
    }
}

/// <summary>A small filled indicator, green when a step is ready and amber when it needs attention.</summary>
internal sealed class StatusDot : Control
{
    private bool ready;

    public StatusDot()
    {
        SetStyle(ControlStyles.SupportsTransparentBackColor | ControlStyles.OptimizedDoubleBuffer | ControlStyles.AllPaintingInWmPaint |
            ControlStyles.UserPaint, true);
        BackColor = Color.Transparent;
        TabStop = false;
        Size = new(14, 14);
        Margin = new(3, 9, 0, 0);
        AccessibleRole = AccessibleRole.Indicator;
        AccessibleName = "Needs attention";
    }

    [DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    internal bool Ready
    {
        get => ready;
        set
        {
            if (ready == value)
                return;
            ready = value;
            AccessibleName = value ? "Ready" : "Needs attention";
            Invalidate();
        }
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        int size = Math.Min(Width, Height) - 2;
        if (size < 2)
            return;
        var color = CockpitTheme.HighContrast ? SystemColors.WindowText : ready ? CockpitTheme.Ready : CockpitTheme.Amber;
        e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
        var dot = new Rectangle((Width - size) / 2, (Height - size) / 2, size, size);
        if (!CockpitTheme.HighContrast)
        {
            using var halo = new SolidBrush(Color.FromArgb(48, color));
            e.Graphics.FillEllipse(halo, dot);
        }
        int inner = Math.Max(2, size / 2);
        using var core = new SolidBrush(color);
        e.Graphics.FillEllipse(core, new Rectangle(dot.X + (size - inner) / 2, dot.Y + (size - inner) / 2, inner, inner));
    }
}
