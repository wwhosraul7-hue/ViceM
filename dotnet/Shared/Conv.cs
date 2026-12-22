using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Linq.Expressions;
using System.Reflection;
using System.Text;
using CitizenFX.Core;

namespace Vimp.Runtime
{
    internal static class Conv
    {
        public static object Default(Type t) => t.IsValueType && Nullable.GetUnderlyingType(t) == null ? Activator.CreateInstance(t) : null;

        public static object Source(string src, Type t)
        {
            if (string.IsNullOrEmpty(src)) return Default(t);
            string id = src.StartsWith("net:", StringComparison.Ordinal) ? src.Substring(4) : src;
#if !CLIENT
            if (t == typeof(Player)) return new Player(id);
#endif
            if (t == typeof(string) || t == typeof(object)) return id;
            return To(id, t);
        }

        public static object To(object v, Type t)
        {
            if (t == typeof(object) || t == null) return v;
            if (v == null) return Default(t);
            Type under = Nullable.GetUnderlyingType(t);
            if (under != null) t = under;
            if (t.IsInstanceOfType(v)) return v;
            if (t.IsEnum) return Enum.ToObject(t, Convert.ToInt64(Number(v), CultureInfo.InvariantCulture));
            if (t == typeof(string))
            {
                if (v is byte[] b) return Encoding.UTF8.GetString(b);
                return Convert.ToString(v, CultureInfo.InvariantCulture);
            }
            if (t == typeof(bool))
            {
                if (v is string s) return s == "true" || s == "1";
                return Convert.ToDouble(Number(v), CultureInfo.InvariantCulture) != 0;
            }
            if (t.IsPrimitive || t == typeof(decimal)) return Numeric(v, t);
            if (t == typeof(Vector3) && v is IList l3) return new Vector3(F(l3, 0), F(l3, 1), F(l3, 2));
            if (t == typeof(Vector2) && v is IList l2) return new Vector2(F(l2, 0), F(l2, 1));
            if (t == typeof(Vector4) && v is IList l4) return new Vector4(F(l4, 0), F(l4, 1), F(l4, 2), F(l4, 3));
            if (t == typeof(Vector3) && v is Vector4 v4) return new Vector3(v4.X, v4.Y, v4.Z);
#if CLIENT
            if (t == typeof(Player)) return new Player(Convert.ToInt32(Number(v), CultureInfo.InvariantCulture));
#else
            if (t == typeof(Player)) return new Player(Convert.ToString(v, CultureInfo.InvariantCulture));
#endif
            if (typeof(Entity).IsAssignableFrom(t) && !t.IsAbstract)
                return Activator.CreateInstance(t, BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic, null, new object[] { Convert.ToInt32(Number(v)) }, null);
            if (t.IsArray && v is IList arr)
            {
                Type et = t.GetElementType();
                Array a = Array.CreateInstance(et, arr.Count);
                for (int i = 0; i < arr.Count; i++) a.SetValue(To(arr[i], et), i);
                return a;
            }
            if (t.IsGenericType)
            {
                Type def = t.GetGenericTypeDefinition();
                Type[] ga = t.GetGenericArguments();
                if (v is IList list && (def == typeof(List<>) || def == typeof(IList<>) || def == typeof(IEnumerable<>) || def == typeof(ICollection<>) || def == typeof(IReadOnlyList<>)))
                {
                    var outList = (IList)Activator.CreateInstance(typeof(List<>).MakeGenericType(ga[0]));
                    foreach (object o in list) outList.Add(To(o, ga[0]));
                    return outList;
                }
                if (v is IDictionary<string, object> map && (def == typeof(Dictionary<,>) || def == typeof(IDictionary<,>) || def == typeof(IReadOnlyDictionary<,>)))
                {
                    var outMap = (IDictionary)Activator.CreateInstance(typeof(Dictionary<,>).MakeGenericType(ga[0], ga[1]));
                    foreach (KeyValuePair<string, object> kv in map) outMap[To(kv.Key, ga[0])] = To(kv.Value, ga[1]);
                    return outMap;
                }
                if (v is IList empty && empty.Count == 0 && (def == typeof(Dictionary<,>) || def == typeof(IDictionary<,>)))
                    return Activator.CreateInstance(typeof(Dictionary<,>).MakeGenericType(ga[0], ga[1]));
            }
            if (t == typeof(IDictionary<string, object>) && v is IList e0 && e0.Count == 0) return new System.Dynamic.ExpandoObject();
            if (typeof(Delegate).IsAssignableFrom(t) && v is Delegate d) return AsDelegate(d, t);
            throw new InvalidCastException($"cannot turn {v.GetType().Name} into {t.Name}");
        }

        private static object Number(object v)
        {
            if (v is string s && double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out double x)) return x;
            if (v is bool b) return b ? 1 : 0;
            return v;
        }

        private static float F(IList l, int i) => i < l.Count && l[i] != null ? Convert.ToSingle(Number(l[i]), CultureInfo.InvariantCulture) : 0f;

        private static object Numeric(object v, Type t)
        {
            v = Number(v);
            bool integral = t != typeof(float) && t != typeof(double) && t != typeof(decimal);
            if (integral && (v is double || v is float))
            {
                double dv = Convert.ToDouble(v, CultureInfo.InvariantCulture);
                v = dv >= long.MinValue && dv <= long.MaxValue ? (object)(long)Math.Truncate(dv) : dv;
            }
            if (integral)
            {
                ulong bits = v is ulong u ? u : unchecked((ulong)Convert.ToInt64(v, CultureInfo.InvariantCulture));
                switch (Type.GetTypeCode(t))
                {
                    case TypeCode.SByte: return unchecked((sbyte)bits);
                    case TypeCode.Byte: return unchecked((byte)bits);
                    case TypeCode.Int16: return unchecked((short)bits);
                    case TypeCode.UInt16: return unchecked((ushort)bits);
                    case TypeCode.Int32: return unchecked((int)bits);
                    case TypeCode.UInt32: return unchecked((uint)bits);
                    case TypeCode.Int64: return unchecked((long)bits);
                    case TypeCode.UInt64: return bits;
                    case TypeCode.Char: return unchecked((char)bits);
                }
            }
            return Convert.ChangeType(v, t, CultureInfo.InvariantCulture);
        }

        private static Delegate AsDelegate(Delegate d, Type t)
        {
            MethodInfo invoke = t.GetMethod("Invoke");
            ParameterExpression[] ps = invoke.GetParameters().Select(p => Expression.Parameter(p.ParameterType, p.Name)).ToArray();
            Expression args = Expression.NewArrayInit(typeof(object), ps.Select(p => Expression.Convert(p, typeof(object))));
            Expression call = Expression.Call(typeof(Conv).GetMethod(nameof(CallAny), BindingFlags.Static | BindingFlags.NonPublic), Expression.Constant(d), args);
            Expression body = invoke.ReturnType == typeof(void)
                ? (Expression)call
                : Expression.Convert(Expression.Call(typeof(Conv).GetMethod(nameof(To)), call, Expression.Constant(invoke.ReturnType, typeof(Type))), invoke.ReturnType);
            return Expression.Lambda(t, body, ps).Compile();
        }

        private static object CallAny(Delegate d, object[] args) => d is CallbackDelegate cb ? cb(args) : d.DynamicInvoke(args);
    }
}
