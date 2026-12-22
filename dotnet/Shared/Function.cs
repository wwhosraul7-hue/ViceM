using System;
using System.Collections.Generic;
using CitizenFX.Core;
using Vimp.Runtime;

namespace CitizenFX.Core.Native
{
    public static class Function
    {
        public static void Call(Hash hash, params InputArgument[] arguments) => Invoke(hash, arguments);

        public static T Call<T>(Hash hash, params InputArgument[] arguments)
        {
            List<object> r = Invoke(hash, arguments);
            return r.Count > 0 ? (T)Conv.To(r[0], typeof(T)) : (T)Conv.Default(typeof(T));
        }

        private static List<object> Invoke(Hash hash, InputArgument[] arguments)
        {
            var args = new object[arguments?.Length ?? 0];
            for (int i = 0; i < args.Length; i++) args[i] = arguments[i]?.Value;
            ulong n = (ulong)hash;
#if !CLIENT
            if (n > 0 && n < (ulong)HashNames.Names.Length) return Resource.Current.Call(HashNames.Names[n], args);
#endif
            return Resource.Current.Call("__vimp_rt_invoke", BaseScript.With(unchecked((long)n), args));
        }
    }

    public class InputArgument
    {
        internal object Value;

        public InputArgument(object value) => Value = value;

        public static implicit operator InputArgument(bool value) => new InputArgument(value);
        public static implicit operator InputArgument(sbyte value) => new InputArgument(value);
        public static implicit operator InputArgument(byte value) => new InputArgument(value);
        public static implicit operator InputArgument(short value) => new InputArgument(value);
        public static implicit operator InputArgument(ushort value) => new InputArgument(value);
        public static implicit operator InputArgument(int value) => new InputArgument(value);
        public static implicit operator InputArgument(uint value) => new InputArgument(value);
        public static implicit operator InputArgument(long value) => new InputArgument(value);
        public static implicit operator InputArgument(ulong value) => new InputArgument(value);
        public static implicit operator InputArgument(float value) => new InputArgument(value);
        public static implicit operator InputArgument(double value) => new InputArgument(value);
        public static implicit operator InputArgument(string value) => new InputArgument(value);
        public static implicit operator InputArgument(Vector2 value) => new InputArgument(value);
        public static implicit operator InputArgument(Vector3 value) => new InputArgument(value);
        public static implicit operator InputArgument(Vector4 value) => new InputArgument(value);
        public static implicit operator InputArgument(Delegate value) => new InputArgument(value);
        public static implicit operator InputArgument(Entity value) => new InputArgument(value?.Handle ?? 0);
#if CLIENT
        public static implicit operator InputArgument(Player value) => new InputArgument(value?.Handle ?? -1);
#else
        public static implicit operator InputArgument(Player value) => new InputArgument(value == null ? null : Resource.Src(value.Handle));
#endif
        public static implicit operator InputArgument(Hash value) => new InputArgument((ulong)value);

        public override string ToString() => Value?.ToString() ?? "";
    }
}
