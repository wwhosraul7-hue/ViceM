using System;
using System.Collections.Generic;
using Vimp.Runtime;

namespace CitizenFX.Core
{
    public class EventHandlerDictionary : Dictionary<string, EventHandlerEntry>
    {
        public new EventHandlerEntry this[string key]
        {
            get
            {
                if (!TryGetValue(key, out EventHandlerEntry e))
                {
                    e = new EventHandlerEntry(key);
                    base[key] = e;
                }
                return e;
            }
            set
            {
                if (value != null) base[key] = value;
            }
        }

        public void Add(string key, Delegate value) => this[key] += value;

        internal void Detach()
        {
            foreach (EventHandlerEntry e in Values) e.Detach();
            Clear();
        }
    }

    public class EventHandlerEntry
    {
        private readonly string eventName;
        private readonly List<Delegate> callbacks = new List<Delegate>();
        private object handle;

        internal EventHandlerEntry(string eventName) => this.eventName = eventName;

        public static EventHandlerEntry operator +(EventHandlerEntry entry, Delegate deleg)
        {
            if (deleg == null) return entry;
            entry.callbacks.Add(deleg);
            entry.Register();
            return entry;
        }

        public static EventHandlerEntry operator -(EventHandlerEntry entry, Delegate deleg)
        {
            entry.callbacks.Remove(deleg);
            return entry;
        }

        private void Register()
        {
            if (handle != null) return;
            Resource r = Resource.Current;
            var dispatch = new RawFunction((src, args) =>
            {
                foreach (Delegate d in callbacks.ToArray()) r.Guarded($"event {eventName}: ", () => r.Invoke(d, args, src));
                return Resource.NoValue;
            });
            List<object> h = r.Call("RegisterNetEvent", eventName, dispatch.AsDelegate());
            handle = h.Count > 0 && h[0] != null ? h[0] : true;
        }

        internal void Detach()
        {
            object h = handle;
            handle = null;
            callbacks.Clear();
            if (h == null || h is bool) return;
            try
            {
                Resource.Current.Call("RemoveEventHandler", h);
            }
            catch (Exception)
            {
            }
        }
    }

    [AttributeUsage(AttributeTargets.Method, AllowMultiple = true)]
    public class EventHandlerAttribute : Attribute
    {
        public EventHandlerAttribute(string name) => Name = name;

        public string Name { get; }
    }

    [AttributeUsage(AttributeTargets.Method)]
    public class TickAttribute : Attribute
    {
    }

    [AttributeUsage(AttributeTargets.Method, AllowMultiple = true)]
    public class CommandAttribute : Attribute
    {
        public CommandAttribute(string command) => Command = command;

        public string Command { get; }

        public bool Restricted { get; set; }
    }

    [AttributeUsage(AttributeTargets.Parameter)]
    public class FromSourceAttribute : Attribute
    {
    }
}
