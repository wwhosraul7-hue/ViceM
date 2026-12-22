using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.Loader;
using System.Text;
using System.Threading;

namespace Vimp.Host
{
    internal static class Program
    {
        private const byte Call = 1, Reply = 2, Fail = 3;

        private static Stream input, output;
        private static uint nextId;
        private static int mainThread;
        private static readonly Dictionary<uint, Frame> Stash = new Dictionary<uint, Frame>();
        private static readonly Dictionary<string, Guest> Guests = new Dictionary<string, Guest>();
        private static readonly List<string> Order = new List<string>();

        private sealed class Frame
        {
            public byte Kind;
            public uint Id;
            public byte[][] Fields;

            public byte[] Field(int i) => i < Fields.Length ? Fields[i] : Array.Empty<byte>();
            public string Text(int i) => Encoding.UTF8.GetString(Field(i));
        }

        private sealed class Guest
        {
            public string Name;
            public ResourceContext Context;
            public Func<string, string, string, string, byte[], byte[]> Op;
        }

        private static int Main()
        {
            input = Console.OpenStandardInput();
            output = Console.OpenStandardOutput();
            mainThread = Environment.CurrentManagedThreadId;
            CultureInfo.DefaultThreadCurrentCulture = CultureInfo.InvariantCulture;
            CultureInfo.DefaultThreadCurrentUICulture = CultureInfo.InvariantCulture;
            CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
            CultureInfo.CurrentUICulture = CultureInfo.InvariantCulture;
            var err = TextWriter.Synchronized(new StreamWriter(Console.OpenStandardError(), new UTF8Encoding(false)) { AutoFlush = true });
            Console.SetOut(err);
            Console.SetError(err);
            while (true)
            {
                Frame f = Read();
                if (f == null) return 0;
                if (f.Kind == Call) Serve(f);
            }
        }

        private static Frame Read()
        {
            byte[] len = ReadExactly(4);
            if (len == null) return null;
            byte[] body = ReadExactly((int)BitConverter.ToUInt32(len, 0));
            if (body == null || body.Length < 6) return null;
            var f = new Frame { Kind = body[0], Id = BitConverter.ToUInt32(body, 1) };
            int n = body[5], at = 6;
            f.Fields = new byte[n][];
            for (int i = 0; i < n; i++)
            {
                int l = (int)BitConverter.ToUInt32(body, at);
                f.Fields[i] = new byte[l];
                Buffer.BlockCopy(body, at + 4, f.Fields[i], 0, l);
                at += 4 + l;
            }
            return f;
        }

        private static byte[] ReadExactly(int n)
        {
            var b = new byte[n];
            int got = 0;
            while (got < n)
            {
                int r = input.Read(b, got, n - got);
                if (r <= 0) return null;
                got += r;
            }
            return b;
        }

        private static void Write(byte kind, uint id, params byte[][] fields)
        {
            int body = 6;
            foreach (byte[] x in fields) body += 4 + x.Length;
            var b = new byte[4 + body];
            BitConverter.GetBytes((uint)body).CopyTo(b, 0);
            b[4] = kind;
            BitConverter.GetBytes(id).CopyTo(b, 5);
            b[9] = (byte)fields.Length;
            int at = 10;
            foreach (byte[] x in fields)
            {
                BitConverter.GetBytes((uint)x.Length).CopyTo(b, at);
                Buffer.BlockCopy(x, 0, b, at + 4, x.Length);
                at += 4 + x.Length;
            }
            output.Write(b, 0, b.Length);
            output.Flush();
        }

        private static byte[] Utf8(string s) => Encoding.UTF8.GetBytes(s ?? "");

        private static void Serve(Frame f)
        {
            byte[] answer;
            try
            {
                answer = Handle(f);
            }
            catch (Exception e)
            {
                Write(Fail, f.Id, Utf8(Message(e)));
                return;
            }
            Write(Reply, f.Id, answer ?? Array.Empty<byte>());
        }

        private static string Message(Exception e)
        {
            while (e is TargetInvocationException && e.InnerException != null) e = e.InnerException;
            return e.Message;
        }

        private static byte[] Handle(Frame f)
        {
            string op = f.Text(0);
            switch (op)
            {
                case "hello":
                    return Utf8(Environment.Version.ToString());
                case "start":
                    Start(f.Text(1), f.Text(2), f.Text(3));
                    return null;
                case "load":
                {
                    Guest g = GuestOf(f.Text(1));
                    string full = f.Text(3);
                    g.Context.AddFolder(Path.GetDirectoryName(full));
                    return g.Op("load", f.Text(2), full, "", f.Field(4));
                }
                case "ref":
                    return GuestOf(f.Text(1)).Op("ref", f.Text(2), f.Text(3), "", f.Field(4));
                case "tick":
                    return Tick();
                case "stop":
                    Stop(f.Text(1));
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

        private static void Start(string name, string dir, string natives)
        {
            if (Guests.ContainsKey(name)) Stop(name);
            var ctx = new ResourceContext(name, dir);
            Assembly runtime = ctx.Runtime;
            MethodInfo start = runtime.GetType("Vimp.Runtime.Boot", true).GetMethod("Start", BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public);
            Func<string, string, string, byte[], byte[]> host = (op, a, b, payload) => HostCall(name, op, a, b, payload);
            var entry = (Func<string, string, string, string, byte[], byte[]>)start.Invoke(null, new object[] { name, dir, natives, host, null });
            Guests[name] = new Guest { Name = name, Context = ctx, Op = entry };
            Order.Add(name);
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
                Order.Remove(name);
                g.Context.Unload();
            }
        }

        private static byte[] Tick()
        {
            var sb = new StringBuilder();
            long began = Stopwatch.GetTimestamp();
            foreach (string name in Order.ToArray())
            {
                if (!Guests.TryGetValue(name, out Guest g)) continue;
                long t0 = Stopwatch.GetTimestamp();
                try
                {
                    g.Op("tick", "", "", "", Array.Empty<byte>());
                }
                catch (Exception e)
                {
                    Console.Error.WriteLine($"{name}: tick: {Message(e)}");
                }
                long us = (Stopwatch.GetTimestamp() - t0) * 1_000_000 / Stopwatch.Frequency;
                long at = (t0 - began) * 1_000_000 / Stopwatch.Frequency;
                // Then when its turn in this tick began and how long it was, for the server's profiler: all of it here.
                sb.Append(name).Append('\t').Append(us).Append('\t').Append(at).Append('\t').Append(us).Append('\n');
            }
            return Utf8(sb.ToString());
        }

        private static byte[] HostCall(string res, string op, string a, string b, byte[] payload)
        {
            if (Environment.CurrentManagedThreadId != mainThread)
                throw new InvalidOperationException("the server can only be called from the script's own thread (await back onto it, as in FiveM)");
            uint id = ++nextId;
            Write(Call, id, Utf8(op), Utf8(res), Utf8(a), Utf8(b), payload ?? Array.Empty<byte>());
            while (true)
            {
                Frame f;
                if (Stash.TryGetValue(id, out f)) Stash.Remove(id);
                else f = Read();
                if (f == null) Environment.Exit(0);
                if (f.Kind == Call)
                {
                    Serve(f);
                    continue;
                }
                if (f.Id != id)
                {
                    Stash[f.Id] = f;
                    continue;
                }
                if (f.Kind == Fail) throw new InvalidOperationException(f.Text(0));
                return f.Field(0);
            }
        }
    }
}
