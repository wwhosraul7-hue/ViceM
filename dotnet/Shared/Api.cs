using System;
using System.Collections;
using System.Collections.Generic;
using System.Dynamic;
using System.Globalization;
using System.Linq;
using Vimp.Runtime;

namespace CitizenFX.Core
{
    public delegate object CallbackDelegate(params object[] args);

    public class ExportDictionary
    {
        public void Add(string name, Delegate method) => Resource.Current.Call("exports", name, method);

        public dynamic this[string resourceName] => new ResourceExports(resourceName);

        private sealed class ResourceExports : DynamicObject
        {
            private readonly string resource;

            public ResourceExports(string resource) => this.resource = resource;

            private CallbackDelegate Fn(string name) => args => Resource.Current.Export(resource, name, args ?? Array.Empty<object>());

            public override bool TryInvokeMember(InvokeMemberBinder binder, object[] args, out object result)
            {
                result = Resource.Current.Export(resource, binder.Name, args);
                return true;
            }

            public override bool TryGetMember(GetMemberBinder binder, out object result)
            {
                result = Fn(binder.Name);
                return true;
            }

            public override bool TryGetIndex(GetIndexBinder binder, object[] indexes, out object result)
            {
                result = Fn(Convert.ToString(indexes.FirstOrDefault(), CultureInfo.InvariantCulture));
                return true;
            }
        }
    }

    public class StateBag
    {
        private readonly string name;

        internal StateBag(string name) => this.name = name;

        public void Set(string key, object data, bool replicated) =>
            Natives.Call("SetStateBagValue", name, key, MsgPack.Pack(data), 0, replicated);

        public dynamic this[string key]
        {
            get => Natives.Get<object>("GetStateBagValue", name, key);
#if CLIENT
            set => Set(key, value, false);
#else
            set => Set(key, value, true);
#endif
        }
    }

    public static class Debug
    {
        public static void Write(string data) => Resource.Current.Write(data ?? "");

        public static void Write(string format, params object[] args) => Write(string.Format(CultureInfo.InvariantCulture, format, args));

        public static void WriteLine() => Write("\n");

        public static void WriteLine(string data) => Write((data ?? "") + "\n");

        public static void WriteLine(string format, params object[] args) => WriteLine(string.Format(CultureInfo.InvariantCulture, format, args));

        public static void WriteLine(object data) => WriteLine(Convert.ToString(data, CultureInfo.InvariantCulture));
    }

    internal static class Natives
    {
        public static T Get<T>(string name, params object[] args)
        {
            List<object> r = Resource.Current.Call(name, args);
            return r.Count > 0 ? (T)Conv.To(r[0], typeof(T)) : (T)Conv.Default(typeof(T));
        }

        public static void Call(string name, params object[] args) => Resource.Current.Call(name, args);
    }
}
