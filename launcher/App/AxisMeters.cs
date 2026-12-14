using System.Buffers.Binary;

namespace Quasar.Launcher;

internal sealed class AxisMeters : Control
{
    private static readonly string[] Names = ["Aim X", "Aim Y", "Rotation", "Sight X", "Sight Y", "Sidestep", "Brake", "Accelerator"];
    private readonly int[] values = new int[Names.Length];

    public AxisMeters()
    {
        Height = 162;
        Width = 245;
        DoubleBuffered = true;
        TabStop = false;
        AccessibleName = "Live mapped axis and pedal meters";
        Reset();
    }

    public void Reset()
    {
        Array.Clear(values);
        Describe();
        Invalidate();
    }

    public void UpdateReport(ReadOnlySpan<byte> report)
    {
        var changed = false;
        for (var index = 0; index < values.Length; index++)
        {
            int position = Position(report, index);
            if (position == values[index])
                continue;
            values[index] = position;
            changed = true;
        }
        if (changed)
        {
            Describe();
            Invalidate();
        }
    }

    internal static int Position(ReadOnlySpan<byte> report, int index)
    {
        int raw = BinaryPrimitives.ReadUInt16LittleEndian(report[(8 + index * 2)..]);
        int position = index switch
        {
            < 2 => (raw - 32768) * 100 / 32768,
            < 5 => unchecked((short)raw) * 100 / 32767,
            _ => raw * 100 / 65280
        };
        return Math.Clamp(position, -100, 100);
    }

    private void Describe() => AccessibleDescription = string.Join(", ", Names.Zip(values, (name, value) => $"{name} {value}%"));

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        bool plain = CockpitTheme.HighContrast;
        using var track = new SolidBrush(plain ? SystemColors.Window : Color.FromArgb(44, 49, 57));
        using var axisFill = new SolidBrush(plain ? SystemColors.Highlight : CockpitTheme.Ready);
        using var pedalFill = new SolidBrush(plain ? SystemColors.Highlight : CockpitTheme.Amber);
        using var tick = new Pen(plain ? SystemColors.WindowText : Color.FromArgb(120, CockpitTheme.Muted));
        using var outline = new Pen(SystemColors.WindowText);
        int row = Math.Max(1, Height / Names.Length);
        int textWidth = CockpitTheme.Logical(this, 88);
        int scaleWidth = Math.Max(1, Width - textWidth - CockpitTheme.Logical(this, 48));
        var flags = TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix;
        e.Graphics.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
        for (var index = 0; index < Names.Length; index++)
        {
            int top = row * index;
            int barHeight = Math.Max(4, row * 2 / 5);
            var bar = new Rectangle(textWidth, top + (row - barHeight) / 2, scaleWidth, barHeight);
            using (var trackShape = CockpitTheme.Rounded(bar, barHeight / 2))
            {
                e.Graphics.FillPath(track, trackShape);
                if (plain)
                    e.Graphics.DrawPath(outline, trackShape);
            }
            bool centered = index < 5;
            int zero = centered ? bar.X + bar.Width / 2 : bar.X;
            int end = zero + (centered ? bar.Width / 2 : bar.Width) * values[index] / 100;
            if (end != zero)
            {
                var level = new Rectangle(Math.Min(zero, end), bar.Y, Math.Max(1, Math.Abs(end - zero)), bar.Height);
                using var levelShape = CockpitTheme.Rounded(level, barHeight / 2);
                e.Graphics.FillPath(centered ? axisFill : pedalFill, levelShape);
            }
            if (centered)
                e.Graphics.DrawLine(tick, zero, bar.Y - 2, zero, bar.Bottom + 1);
            TextRenderer.DrawText(e.Graphics, Names[index], Font, new Rectangle(0, top, textWidth, row), CockpitTheme.Muted, flags);
            TextRenderer.DrawText(e.Graphics, $"{values[index]}%", Font,
                new Rectangle(bar.Right, top, Math.Max(0, Width - bar.Right), row),
                values[index] == 0 ? CockpitTheme.Muted : CockpitTheme.Text, flags | TextFormatFlags.Right);
        }
    }
}
