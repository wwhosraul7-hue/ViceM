using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace Vimp.Host
{
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct Buf
    {
        public byte* P;
        public int N;
    }

    internal static unsafe class Game
    {
        private static delegate* unmanaged<Buf*, int, Buf*, int> host;
        private static delegate* unmanaged<void*, byte*, int, void> put;
        private static int thread;
        private static readonly Dictionary<string, Guest> Guests = new Dictionary<string, Guest>();
        private static readonly ConcurrentQueue<string> ConsoleLines = new ConcurrentQueue<string>();

        private sealed class Guest
        {
            public ResourceContext Context;
            public Func<string, string, string, string, byte[], byte[]> Op;
        }

        [UnmanagedCallersOnly]
        private static int Init(IntPtr hostCall, IntPtr putAnswer)
        {
            try
            {
                host = (delegate* unmanaged<Buf*, int, Buf*, int>)hostCall;
                put = (delegate* unmanaged<void*, byte*, int, void>)putAnswer;
                thread = Environment.CurrentManagedThreadId;
                CultureInfo.DefaultThreadCurrentCulture = CultureInfo.InvariantCulture;
                CultureInfo.DefaultThreadCurrentUICulture = CultureInfo.InvariantCulture;
                CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
                CultureInfo.CurrentUICulture = CultureInfo.InvariantCulture;
                var lines = TextWriter.Synchronized(new LineWriter());
                Console.SetOut(lines);
                Console.SetError(lines);
                return 0;
            }
            catch
            {
                return 1;
            }
        }

        [UnmanagedCallersOnly]
        private static int Dispatch(Buf* fields, int count, void* answer)
        {
            byte[] result;
            int rc = 0;
            try
            {
                var f = new byte[count][];
                for (int i = 0; i < count; i++) f[i] = new ReadOnlySpan<byte>(fields[i].P, fields[i].N).ToArray();
                result = Handle(f) ?? Array.Empty<byte>();
            }
            catch (Exception e)
            {
                result = Utf8(Message(e));
                rc = 1;
            }
            try
            {
                FlushConsole();
            }
            catch
            {
            }
            fixed (byte* p = result) put(answer, p, result.Length);
            return rc;
        }

        private static byte[] Utf8(string s) => Encoding.UTF8.GetBytes(s ?? "");

        private static string Text(byte[][] f, int i) => i < f.Length ? Encoding.UTF8.GetString(f[i]) : "";

        private static byte[] Field(byte[][] f, int i) => i < f.Length ? f[i] : Array.Empty<byte>();

        private static string Message(Exception e)
        {
            while (e is TargetInvocationException && e.InnerException != null) e = e.InnerException;
            return e.Message;
        }

        private static byte[] Handle(byte[][] f)
        {
            string op = Text(f, 0), res = Text(f, 1);
            switch (op)
            {
                case "hello":
                    return Utf8(Environment.Version.ToString());
                case "start":
                    Start(res);
                    return null;
                case "load":
                    return GuestOf(res).Op("load", Text(f, 2), "", "", Field(f, 4));
                case "ref":
                    return GuestOf(res).Op("ref", Text(f, 2), Text(f, 3), "", Field(f, 4));
                case "tick":
                    return GuestOf(res).Op("tick", "", "", "", Array.Empty<byte>());
                case "stop":
                    Stop(res);
                    return null;
                default:
                    throw new InvalidOperationException("unknown call " + op);
            }
        }

        private static Guest GuestOf(string name)
        {
            if (!Guests.TryGetValue(name, out Guest g)) throw new InvalidOperationException("no C# resource " + name);
            return g;
        }

        private static void Start(string name)
        {
            if (Guests.ContainsKey(name)) Stop(name);
            Func<string, byte[]> file = n => File(name, n);
            var ctx = new ResourceContext(name, "", file);
            MethodInfo start = ctx.Runtime.GetType("Vimp.Runtime.Boot", true).GetMethod("Start", BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public);
            Func<string, string, string, byte[], byte[]> call = (op, a, b, payload) => HostCall(name, op, a, b, payload);
            var entry = (Func<string, string, string, string, byte[], byte[]>)start.Invoke(null, new object[] { name, "", "", call, file });
            Guests[name] = new Guest { Context = ctx, Op = entry };
        }

        private static void Stop(string name)
        {
            if (!Guests.TryGetValue(name, out Guest g)) return;
            try
            {
                g.Op("stop", "", "", "", Array.Empty<byte>());
            }
            finally
            {
                Guests.Remove(name);
                g.Context.Unload();
            }
        }

        private static byte[] File(string res, string name)
        {
            byte[] b = HostCall(res, "file", name, "", Array.Empty<byte>());
            return b.Length > 0 ? b : null;
        }

        private static byte[] HostCall(string res, string op, string a, string b, byte[] payload)
        {
            if (Environment.CurrentManagedThreadId != thread)
                throw new InvalidOperationException("the game can only be called from the script's own thread (await back onto it, as in FiveM)");
            byte[][] f = { Utf8(res), Utf8(op), Utf8(a), Utf8(b), payload ?? Array.Empty<byte>() };
            var handles = new GCHandle[f.Length];
            var bufs = stackalloc Buf[f.Length];
            try
            {
                for (int i = 0; i < f.Length; i++)
                {
                    handles[i] = GCHandle.Alloc(f[i], GCHandleType.Pinned);
                    bufs[i] = new Buf { P = (byte*)handles[i].AddrOfPinnedObject(), N = f[i].Length };
                }
                Buf result;
                int rc = host(bufs, f.Length, &result);
                byte[] answer = new ReadOnlySpan<byte>(result.P, result.N).ToArray();
                if (rc != 0) throw new InvalidOperationException(Encoding.UTF8.GetString(answer));
                return answer;
            }
            finally
            {
                foreach (GCHandle h in handles)
                    if (h.IsAllocated) h.Free();
            }
        }

        private static void FlushConsole()
        {
            while (ConsoleLines.TryDequeue(out string line)) HostCall("cs", "print", line, "", Array.Empty<byte>());
        }

        private sealed class LineWriter : TextWriter
        {
            private readonly StringBuilder line = new StringBuilder();

            public override Encoding Encoding => Encoding.UTF8;

            public override void Write(char value)
            {
                if (value == '\n')
                {
                    ConsoleLines.Enqueue(line.ToString().TrimEnd('\r'));
                    line.Clear();
                }
                else if (line.Length < 4000)
                {
                    line.Append(value);
                }
            }
        }
    }
}
