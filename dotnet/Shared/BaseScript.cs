using System;
using System.Collections.Generic;
using System.Linq;
using System.Linq.Expressions;
using System.Reflection;
using System.Threading.Tasks;
using Vimp.Runtime;

namespace CitizenFX.Core
{
    public abstract class BaseScript
    {
        private readonly List<Func<Task>> ticks = new List<Func<Task>>();
        private readonly Dictionary<Func<Task>, Task> running = new Dictionary<Func<Task>, Task>();
        private bool attached;

        protected BaseScript()
        {
            EventHandlers = new EventHandlerDictionary();
            Exports = new ExportDictionary();
            Players = new PlayerList();
        }

        protected EventHandlerDictionary EventHandlers { get; }

        protected ExportDictionary Exports { get; }

        protected PlayerList Players { get; }

        protected event Func<Task> Tick
        {
            add => RegisterTick(value);
            remove => UnregisterTick(value);
        }

        public static StateBag GlobalState => new StateBag("global");

#if CLIENT
        public static Player LocalPlayer => new Player(Natives.Get<int>("PlayerId"));
#endif

        public static Task Delay(int msecs) => Resource.Current.Delay(msecs);

        public static void TriggerEvent(string eventName, params object[] args) => Resource.Current.Call("TriggerEvent", With(eventName, args));

#if CLIENT
        public static void TriggerServerEvent(string eventName, params object[] args) => Resource.Current.Call("TriggerServerEvent", With(eventName, args));

        public static void TriggerLatentServerEvent(string eventName, int bytesPerSecond, params object[] args) =>
            Resource.Current.Call("TriggerLatentServerEvent", With(eventName, bytesPerSecond, args));
#else
        public static void TriggerClientEvent(string eventName, params object[] args) =>
            Resource.Current.Call("TriggerClientEvent", With(eventName, -1, args));

        public static void TriggerClientEvent(Player player, string eventName, params object[] args) =>
            Resource.Current.Call("TriggerClientEvent", With(eventName, Resource.Src(player.Handle), args));

        public static void TriggerLatentClientEvent(string eventName, int bytesPerSecond, params object[] args) =>
            Resource.Current.Call("TriggerLatentClientEvent", With(eventName, -1, bytesPerSecond, args));

        public static void TriggerLatentClientEvent(Player player, string eventName, int bytesPerSecond, params object[] args) =>
            Resource.Current.Call("TriggerLatentClientEvent", With(eventName, Resource.Src(player.Handle), bytesPerSecond, args));
#endif

        public static void RegisterScript(BaseScript script) => Resource.Current.AddScript(script);

        public static void UnregisterScript(BaseScript script) => Resource.Current.RemoveScript(script);

        internal static object[] With(object a, object[] rest) => new[] { a }.Concat(rest ?? Array.Empty<object>()).ToArray();

        internal static object[] With(object a, object b, object[] rest) => new[] { a, b }.Concat(rest ?? Array.Empty<object>()).ToArray();

        internal static object[] With(object a, object b, object c, object[] rest) => new[] { a, b, c }.Concat(rest ?? Array.Empty<object>()).ToArray();

        internal void RegisterTick(Func<Task> tick)
        {
            if (tick != null) ticks.Add(tick);
        }

        internal void UnregisterTick(Func<Task> tick)
        {
            ticks.Remove(tick);
            if (tick != null) running.Remove(tick);
        }

        internal void RunTicks()
        {
            Resource r = Resource.Current;
            foreach (Func<Task> t in ticks.ToArray())
            {
                if (running.TryGetValue(t, out Task busy) && !busy.IsCompleted) continue;
                Task task;
                try
                {
                    task = t() ?? Task.CompletedTask;
                }
                catch (Exception e)
                {
                    r.Report($"{GetType().Name} tick: ", e);
                    continue;
                }
                running[t] = task;
                r.Watch($"{GetType().Name} tick: ", task);
            }
        }

        internal void Attach()
        {
            if (attached) return;
            attached = true;
            const BindingFlags all = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static;
            foreach (MethodInfo m in GetType().GetMethods(all))
            {
                object target = m.IsStatic ? null : this;
                try
                {
                    foreach (EventHandlerAttribute a in m.GetCustomAttributes<EventHandlerAttribute>())
                        EventHandlers[a.Name] += m.CreateDelegate(DelegateType(m), target);
                    if (m.IsDefined(typeof(TickAttribute)))
                    {
                        if (m.ReturnType != typeof(Task) || m.GetParameters().Length != 0)
                            throw new InvalidOperationException("a [Tick] method takes nothing and returns a Task");
                        RegisterTick((Func<Task>)m.CreateDelegate(typeof(Func<Task>), target));
                    }
                    foreach (CommandAttribute a in m.GetCustomAttributes<CommandAttribute>())
                        Command.Register(a.Command, m.CreateDelegate(DelegateType(m), target), a.Restricted);
                }
                catch (Exception e)
                {
                    Resource.Current.Report($"{GetType().Name}.{m.Name}: ", e);
                }
            }
        }

        internal void Detach()
        {
            ticks.Clear();
            running.Clear();
            EventHandlers.Detach();
        }

        private static Type DelegateType(MethodInfo m) =>
            Expression.GetDelegateType(m.GetParameters().Select(p => p.ParameterType).Concat(new[] { m.ReturnType }).ToArray());
    }

    internal static class Command
    {
        public static void Register(string name, Delegate fn, bool restricted)
        {
            Resource r = Resource.Current;
            ParameterInfo[] ps = fn.Method.GetParameters();
            Func<string, object[], object> raw = (src, a) =>
            {
                object source = a.Length > 0 ? a[0] : 0;
                var args = a.Length > 1 ? a[1] as List<object> ?? new List<object>() : new List<object>();
                string line = a.Length > 2 ? a[2] as string ?? "" : "";
                var call = new object[ps.Length];
                bool sourceTaken = false;
                for (int i = 0; i < ps.Length; i++)
                {
                    Type t = ps[i].ParameterType;
                    if (t == typeof(Player))
                    {
#if CLIENT
                        call[i] = new Player(Natives.Get<int>("PlayerId"));
#else
                        string id = Convert.ToString(source, System.Globalization.CultureInfo.InvariantCulture);
                        call[i] = id == "0" || id == "" ? null : new Player(id);
#endif
                        sourceTaken = true;
                    }
                    else if (!sourceTaken && (t.IsPrimitive || ps[i].IsDefined(typeof(FromSourceAttribute))))
                    {
                        call[i] = Conv.To(source, t);
                        sourceTaken = true;
                    }
                    else if (t == typeof(string)) call[i] = line;
                    else call[i] = Conv.To(args, t == typeof(object) ? typeof(List<object>) : t);
                }
                r.Guarded($"command {name}: ", () => fn.DynamicInvoke(call));
                return Resource.NoValue;
            };
            r.Call("RegisterCommand", name, new RawFunction(raw).AsDelegate(), restricted);
        }
    }
}
