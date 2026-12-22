using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.Loader;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using CitizenFX.Core;

namespace Vimp.Runtime
{
    internal static class Boot
    {
        internal static Func<string, string, string, string, byte[], byte[]> Start(string name, string dir, string natives,
            Func<string, string, string, byte[], byte[]> host, Func<string, byte[]> file)
        {
            var r = new Resource(name, dir, natives, host, file);
            Resource.Current = r;
            return r.Op;
        }
    }

    internal sealed class Resource
    {
        internal static Resource Current;

        internal readonly string Name, Dir;
        internal readonly HashSet<string> Natives;
        private readonly Func<string, string, string, byte[], byte[]> host;
        private readonly Func<string, byte[]> file;
        private readonly int mainThread = Environment.CurrentManagedThreadId;
        private readonly Context context;
        private readonly Stopwatch clock = Stopwatch.StartNew();

        private sealed class Ref
        {
            public Func<string, object[], object> Call;
            public bool Once;
        }

        private readonly Dictionary<int, Ref> refs = new Dictionary<int, Ref>();
        private readonly Dictionary<object, int> refIds = new Dictionary<object, int>(ReferenceEqualityComparer.Instance);
        private int nextRef;

        private readonly List<BaseScript> scripts = new List<BaseScript>();
        private readonly List<(long Due, TaskCompletionSource Done)> timers = new List<(long, TaskCompletionSource)>();
        private readonly StringBuilder pending = new StringBuilder();
        private bool stopped;

        internal string Source = "";

        internal static readonly object NoValue = new object();

        internal Resource(string name, string dir, string natives, Func<string, string, string, byte[], byte[]> host, Func<string, byte[]> file)
        {
            this.file = file;
            Name = name;
            Dir = dir;
            Natives = new HashSet<string>((natives ?? "").Split('\n', StringSplitOptions.RemoveEmptyEntries));
            this.host = host;
            context = new Context(this);
        }

        internal bool OnMainThread => Environment.CurrentManagedThreadId == mainThread;

        internal byte[] Op(string op, string a, string b, string c, byte[] payload)
        {
            SynchronizationContext prev = SynchronizationContext.Current;
            SynchronizationContext.SetSynchronizationContext(context);
            try
            {
                switch (op)
                {
                    case "load":
                        Load(a, b, payload);
                        return null;
                    case "ref":
                        return CallRef(a, b, payload);
                    case "tick":
                        Tick();
                        return null;
                    case "stop":
                        Stop();
                        return null;
                }
                throw new InvalidOperationException("unknown call " + op);
            }
            finally
            {
                SynchronizationContext.SetSynchronizationContext(prev);
            }
        }

        private void Load(string file, string path, byte[] bytes)
        {
            var alc = AssemblyLoadContext.GetLoadContext(typeof(Resource).Assembly);
            byte[] pdb = null;
            if (path.Length > 0 && File.Exists(Path.ChangeExtension(path, ".pdb"))) pdb = File.ReadAllBytes(Path.ChangeExtension(path, ".pdb"));
            else if (this.file != null) pdb = this.file(Path.ChangeExtension(file, ".pdb"));
            Assembly asm;
            using (var dll = new MemoryStream(bytes))
            using (MemoryStream symbols = pdb != null && pdb.Length > 0 ? new MemoryStream(pdb) : null)
                asm = alc.LoadFromStream(dll, symbols);
            Type[] types;
            try
            {
                types = asm.GetTypes();
            }
            catch (ReflectionTypeLoadException e)
            {
                foreach (Exception le in e.LoaderExceptions.Where(x => x != null).Take(5)) Print($"{file}: {le.Message}");
                types = e.Types.Where(t => t != null).ToArray();
            }
            foreach (Type t in types)
            {
                if (t.IsAbstract || !typeof(BaseScript).IsAssignableFrom(t)) continue;
                if (t.GetConstructor(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic, null, Type.EmptyTypes, null) == null) continue;
                try
                {
                    var s = (BaseScript)Activator.CreateInstance(t, nonPublic: true);
                    AddScript(s);
                }
                catch (Exception e)
                {
                    Report($"{file}: {t.FullName}: ", e);
                }
            }
        }

        internal void AddScript(BaseScript s)
        {
            if (scripts.Contains(s)) return;
            scripts.Add(s);
            s.Attach();
        }

        internal void RemoveScript(BaseScript s)
        {
            if (scripts.Remove(s)) s.Detach();
        }

        private void Stop()
        {
            stopped = true;
            foreach (BaseScript s in scripts.ToArray()) s.Detach();
            scripts.Clear();
            lock (timers) timers.Clear();
            refs.Clear();
            refIds.Clear();
            Flush();
        }

        private void Tick()
        {
            if (stopped) return;
            long now = clock.ElapsedMilliseconds;
            List<TaskCompletionSource> due = null;
            lock (timers)
            {
                for (int i = 0; i < timers.Count; i++)
                {
                    if (timers[i].Due > now) continue;
                    (due ??= new List<TaskCompletionSource>()).Add(timers[i].Done);
                    timers.RemoveAt(i--);
                }
            }
            if (due != null)
                foreach (TaskCompletionSource d in due) d.TrySetResult();
            context.Drain();
            foreach (BaseScript s in scripts.ToArray()) s.RunTicks();
            context.Drain();
            Flush();
        }

        internal Task Delay(int ms)
        {
            var tcs = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            lock (timers) timers.Add((clock.ElapsedMilliseconds + Math.Max(0, ms), tcs));
            return tcs.Task;
        }

        private byte[] Host(string op, string a, string b, byte[] payload)
        {
            if (stopped) throw new InvalidOperationException($"resource {Name} is stopped");
            if (!OnMainThread)
                throw new InvalidOperationException("natives can only be called from the script's own thread: await back onto it (no ConfigureAwait(false)), as in FiveM");
            return host(op, a, b, payload);
        }

        internal List<object> Call(string name, params object[] args) => MsgPack.UnpackArgs(Host("call", name, "", MsgPack.PackArgs(args)));

        internal Task<List<object>> CallAsync(string name, params object[] args)
        {
            var tcs = new TaskCompletionSource<List<object>>(TaskCreationOptions.RunContinuationsAsynchronously);
            CallbackDelegate done = new RawFunction((src, r) =>
            {
                if (r.Length > 0 && r[0] is bool ok && ok) tcs.TrySetResult(r.Skip(1).ToList());
                else tcs.TrySetException(new InvalidOperationException(r.Length > 1 ? Convert.ToString(r[1], System.Globalization.CultureInfo.InvariantCulture) : name + " failed"));
                return null;
            }, once: true).AsDelegate();
            Call("__vimp_rt_async", BaseScript.With(name, done, args));
            return tcs.Task;
        }

        internal object Export(string resource, string name, object[] args) =>
            Settle(MsgPack.UnpackArgs(Host("export", resource, name, MsgPack.PackArgs(args))));

        internal object CallForeignRef(string reference, object[] args) => Settle(MsgPack.UnpackArgs(Host("ref", reference, "", MsgPack.PackArgs(args))));

        internal void Print(string text)
        {
            text = (text ?? "").TrimEnd('\r', '\n');
            if (OnMainThread && !stopped) host("print", text, "", Array.Empty<byte>());
            else Console.Error.WriteLine($"[{Name}] {text}");
        }

        internal void Write(string text)
        {
            lock (pending)
            {
                pending.Append(text);
                string all = pending.ToString();
                int nl = all.LastIndexOf('\n');
                if (nl < 0) return;
                pending.Clear().Append(all.Substring(nl + 1));
                text = all.Substring(0, nl);
            }
            foreach (string line in text.Split('\n')) Print(line);
        }

        private void Flush()
        {
            string rest;
            lock (pending)
            {
                rest = pending.ToString();
                pending.Clear();
            }
            if (rest.Length > 0) Print(rest);
        }

        internal void Report(string where, Exception e)
        {
            while (e is TargetInvocationException && e.InnerException != null) e = e.InnerException;
            if (e is AggregateException ae && ae.InnerExceptions.Count == 1) e = ae.InnerExceptions[0];
            string text = where + Trace(e);
#if CLIENT
            if (OnMainThread && !stopped)
            {
                host("error", text, "", Array.Empty<byte>());
                return;
            }
#endif
            Print("error: " + text);
        }

        private static string Trace(Exception e)
        {
            var keep = e.ToString().Replace("\r\n", "\n").Split('\n').Where(l =>
                !l.Contains(" Vimp.Runtime.") && !l.Contains(" System.Reflection.") && !l.Contains(" InvokeStub_") &&
                !l.StartsWith("--- End of stack trace", StringComparison.Ordinal));
            return string.Join("\n", keep);
        }

        private object Settle(List<object> results)
        {
            object first = results.Count > 0 ? results[0] : null;
            if (first is IDictionary<string, object> d && d.TryGetValue("__cfx_async_retval", out object later) && later is CallbackDelegate wait)
            {
                var tcs = new TaskCompletionSource<object>(TaskCreationOptions.RunContinuationsAsynchronously);
                Func<string, object[], object> answer = (src, a) =>
                {
                    object err = a.Length > 1 ? a[1] : null;
                    if (err != null && !(err is bool b && !b)) tcs.TrySetException(new Exception(Convert.ToString(err)));
                    else tcs.TrySetResult(a.Length > 0 && a[0] is List<object> l ? (l.Count > 0 ? l[0] : null) : a.Length > 0 ? a[0] : null);
                    return NoValue;
                };
                wait(new RawFunction(answer, once: true).AsDelegate());
                return tcs.Task;
            }
            return first;
        }

        internal string RefOf(Delegate fn)
        {
            if (ForeignRefs.TryGet(fn, out string foreign)) return foreign;
            if (fn.Target is RawFunction raw) return Keep(raw, raw.Call, raw.Once);
            return Keep(fn, (src, args) => Invoke(fn, args, src), false);
        }

        internal string RefOf(RawFunction raw) => Keep(raw, raw.Call, raw.Once);

        private string Keep(object key, Func<string, object[], object> call, bool once)
        {
            if (!refIds.TryGetValue(key, out int id))
            {
                id = ++nextRef;
                refs[id] = new Ref { Call = call, Once = once };
                if (!once) refIds[key] = id;
            }
            return $"{Name}:cs{id}";
        }

        internal CallbackDelegate RefFunction(string reference)
        {
            string own = Name + ":cs";
            if (reference.StartsWith(own, StringComparison.Ordinal) && int.TryParse(reference.Substring(own.Length), out int id) && refs.TryGetValue(id, out Ref r))
                return args => r.Call(Source, args ?? Array.Empty<object>());
            CallbackDelegate cb = args => CallForeignRef(reference, args ?? Array.Empty<object>());
            ForeignRefs.Add(cb, reference);
            return cb;
        }

        private byte[] CallRef(string id, string src, byte[] payload)
        {
            if (!int.TryParse(id, out int n) || !refs.TryGetValue(n, out Ref r)) throw new InvalidOperationException($"no such function reference {Name}:cs{id}");
            if (r.Once) refs.Remove(n);
            object[] args = MsgPack.UnpackArgs(payload).ToArray();
            string prev = Source;
            Source = src ?? "";
            object result;
            try
            {
                result = r.Call(Source, args);
            }
            finally
            {
                Source = prev;
            }
            if (result is Task task) return MsgPack.PackArgs(new object[] { AsyncMarker(task) });
            return MsgPack.PackArgs(result == NoValue ? Array.Empty<object>() : new[] { result });
        }

        private Dictionary<string, object> AsyncMarker(Task task)
        {
            Func<string, object[], object> later = (src, a) =>
            {
                var cb = a.Length > 0 ? a[0] as CallbackDelegate : null;
                if (cb == null) return NoValue;
                task.ContinueWith(t =>
                {
                    if (t.IsFaulted || t.IsCanceled)
                    {
                        Exception e = t.Exception?.InnerException ?? new TaskCanceledException();
                        cb(false, e.Message);
                    }
                    else cb(new List<object> { ResultOf(t) });
                }, TaskScheduler.FromCurrentSynchronizationContext());
                return NoValue;
            };
            return new Dictionary<string, object> { ["__cfx_async_retval"] = new RawFunction(later, once: true).AsDelegate() };
        }

        internal static object ResultOf(Task t)
        {
            Type type = t.GetType();
            if (!type.IsGenericType) return null;
            PropertyInfo p = type.GetProperty("Result");
            if (p == null || p.PropertyType.Name == "VoidTaskResult") return null;
            return p.GetValue(t);
        }

        internal object Invoke(Delegate fn, object[] args, string src)
        {
            ParameterInfo[] ps = fn.Method.GetParameters();
            var call = new object[ps.Length];
            int ai = 0;
            for (int i = 0; i < ps.Length; i++)
            {
                ParameterInfo p = ps[i];
                if (p.IsDefined(typeof(FromSourceAttribute), false))
                {
                    call[i] = Conv.Source(src, p.ParameterType);
                    continue;
                }
                if (i == ps.Length - 1 && p.IsDefined(typeof(ParamArrayAttribute), false))
                {
                    Type et = p.ParameterType.GetElementType();
                    Array rest = Array.CreateInstance(et, Math.Max(0, args.Length - ai));
                    for (int k = 0; ai < args.Length; k++, ai++) rest.SetValue(Conv.To(args[ai], et), k);
                    call[i] = rest;
                    continue;
                }
                if (ai < args.Length) call[i] = Conv.To(args[ai++], p.ParameterType);
                else call[i] = p.HasDefaultValue ? p.DefaultValue : Conv.Default(p.ParameterType);
            }
            object r;
            try
            {
                r = fn.DynamicInvoke(call);
            }
            catch (TargetInvocationException e) when (e.InnerException != null)
            {
                System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(e.InnerException).Throw();
                throw;
            }
            return fn.Method.ReturnType == typeof(void) ? NoValue : r;
        }

        internal void Guarded(string where, Func<object> call)
        {
            try
            {
                object r = call();
                if (r is Task t) Watch(where, t);
            }
            catch (Exception e)
            {
                Report(where, e);
            }
        }

        internal void Watch(string where, Task t)
        {
            if (t.IsCompleted)
            {
                if (t.IsFaulted) Report(where, t.Exception);
                return;
            }
            t.ContinueWith(x => Report(where, x.Exception), CancellationToken.None, TaskContinuationOptions.OnlyOnFaulted, TaskScheduler.FromCurrentSynchronizationContext());
        }

        internal static object Src(string id) => long.TryParse(id, out long n) ? n : (object)id;

        private sealed class Context : SynchronizationContext
        {
            private readonly Resource r;
            private readonly ConcurrentQueue<(SendOrPostCallback Fn, object State)> queue = new ConcurrentQueue<(SendOrPostCallback, object)>();

            public Context(Resource r) => this.r = r;

            public override void Post(SendOrPostCallback d, object state) => queue.Enqueue((d, state));

            public override void Send(SendOrPostCallback d, object state)
            {
                if (r.OnMainThread) d(state);
                else Post(d, state);
            }

            public override SynchronizationContext CreateCopy() => this;

            public void Drain()
            {
                for (int n = 0; n < 100_000 && queue.TryDequeue(out var w); n++)
                {
                    try
                    {
                        w.Fn(w.State);
                    }
                    catch (Exception e)
                    {
                        r.Report("", e);
                    }
                }
            }
        }
    }

    internal sealed class RawFunction
    {
        public readonly Func<string, object[], object> Call;
        public readonly bool Once;

        public RawFunction(Func<string, object[], object> call, bool once = false)
        {
            Call = call;
            Once = once;
        }

        public CallbackDelegate AsDelegate() => Invoke;

        private object Invoke(params object[] args) => Call(Resource.Current.Source, args ?? Array.Empty<object>());

        public static implicit operator CallbackDelegate(RawFunction f) => f.AsDelegate();
    }

    internal static class ForeignRefs
    {
        private static readonly System.Runtime.CompilerServices.ConditionalWeakTable<Delegate, string> Table =
            new System.Runtime.CompilerServices.ConditionalWeakTable<Delegate, string>();

        public static void Add(Delegate d, string reference) => Table.AddOrUpdate(d, reference);

        public static bool TryGet(Delegate d, out string reference) => Table.TryGetValue(d, out reference);
    }
}
