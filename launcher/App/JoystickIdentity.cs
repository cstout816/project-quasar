using System.Runtime.InteropServices;

namespace Quasar.Launcher;

// DirectInput's read-only joystick configuration gives the instance GUID for a configured slot.
internal sealed class JoystickIdentity : IDisposable
{
    private static readonly Guid DirectInput8W = new("BF798031-483A-4DA2-AA99-5D64ED369700");
    private static readonly Guid JoyConfig8 = new("EB0D7DFA-1990-4F27-B4D6-EDF2EEC4A44C");
    private readonly IntPtr configuration;
    private readonly GetConfig? getConfig;

    public JoystickIdentity()
    {
        if (DirectInput8Create(GetModuleHandle(null), 0x800, in DirectInput8W, out var directInput, IntPtr.Zero) < 0)
            return;
        try
        {
            var interfaceId = JoyConfig8;
            if (Marshal.QueryInterface(directInput, in interfaceId, out configuration) == 0)
            {
                // IUnknown (3 slots), then eight IDirectInputJoyConfig8 methods precede GetConfig.
                var vtable = Marshal.ReadIntPtr(configuration);
                getConfig = Marshal.GetDelegateForFunctionPointer<GetConfig>(Marshal.ReadIntPtr(vtable, 11 * IntPtr.Size));
            }
        }
        finally { Marshal.Release(directInput); }
    }

    public string? ForSlot(uint slot)
    {
        var data = new Configuration { Size = (uint)Marshal.SizeOf<Configuration>() };
        return getConfig is not null && getConfig(configuration, slot, ref data, 1 /* DIJC_GUIDINSTANCE */) == 0 &&
            data.Instance != Guid.Empty ? $"dinput:{data.Instance:N}" : null;
    }

    public void Dispose()
    {
        if (configuration != IntPtr.Zero)
            Marshal.Release(configuration);
    }

    // DIJOYCONFIG in dinputd.h. Only dwSize and guidInstance are read or written.
    [StructLayout(LayoutKind.Sequential, Size = 1176)]
    private struct Configuration
    {
        public uint Size;
        public Guid Instance;
    }

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate int GetConfig(IntPtr self, uint slot, ref Configuration configuration, uint flags);

    [DllImport("dinput8.dll")]
    private static extern int DirectInput8Create(IntPtr module, uint version, in Guid iid, out IntPtr result, IntPtr outer);
    [DllImport("kernel32.dll", EntryPoint = "GetModuleHandleW", CharSet = CharSet.Unicode)]
    private static extern IntPtr GetModuleHandle(string? name);
}
