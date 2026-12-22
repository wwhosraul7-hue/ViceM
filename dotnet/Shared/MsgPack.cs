using System;
using System.Buffers.Binary;
using System.Collections;
using System.Collections.Generic;
using System.Dynamic;
using System.IO;
using System.Reflection;
using System.Text;
using CitizenFX.Core;
using CitizenFX.Core.Native;

namespace Vimp.Runtime
{
    internal static class MsgPack
    {
        public const sbyte ExtFuncRef = 10;
        public const sbyte ExtVector2 = 20;

        public static byte[] PackArgs(IList<object> args)
        {
            var w = new Writer();
            w.Array(args.Count);
            foreach (object a in args) w.Value(a, 0);
            return w.ToArray();
        }

        public static byte[] Pack(object value)
        {
            var w = new Writer();
            w.Value(value, 0);
            return w.ToArray();
        }

        private sealed class Writer
        {
            private readonly MemoryStream s = new MemoryStream();

            public byte[] ToArray() => s.ToArray();

            private void Byte(int b) => s.WriteByte((byte)b);

            private void BE(ulong v, int n)
            {
                for (int i = n - 1; i >= 0; i--) s.WriteByte((byte)(v >> (8 * i)));
            }

            private void Head(int len, int fix, int fixMax, int c16, int c32)
            {
                if (len <= fixMax) Byte(fix | len);
                else if (len <= 0xffff)
                {
                    Byte(c16);
                    BE((ulong)len, 2);
                }
                else
                {
                    Byte(c32);
                    BE((ulong)len, 4);
                }
            }

            public void Array(int n) => Head(n, 0x90, 15, 0xdc, 0xdd);

            private void Map(int n) => Head(n, 0x80, 15, 0xde, 0xdf);

            private void Int(long x)
            {
                if (x >= 0)
                {
                    UInt((ulong)x);
                    return;
                }
                if (x >= -32) Byte((int)(x & 0xff));
                else if (x >= sbyte.MinValue)
                {
                    Byte(0xd0);
                    BE((ulong)x, 1);
                }
                else if (x >= short.MinValue)
                {
                    Byte(0xd1);
                    BE((ulong)x, 2);
                }
                else if (x >= int.MinValue)
                {
                    Byte(0xd2);
                    BE((ulong)x, 4);
                }
                else
                {
                    Byte(0xd3);
                    BE((ulong)x, 8);
                }
            }

            private void UInt(ulong x)
            {
                if (x < 128) Byte((int)x);
                else if (x <= byte.MaxValue)
                {
                    Byte(0xcc);
                    BE(x, 1);
                }
                else if (x <= ushort.MaxValue)
                {
                    Byte(0xcd);
                    BE(x, 2);
                }
                else if (x <= uint.MaxValue)
                {
                    Byte(0xce);
                    BE(x, 4);
                }
                else
                {
                    Byte(0xcf);
                    BE(x, 8);
                }
            }

            private void Str(string x)
            {
                byte[] b = Encoding.UTF8.GetBytes(x);
                if (b.Length <= 31) Byte(0xa0 | b.Length);
                else if (b.Length <= 0xff)
                {
                    Byte(0xd9);
                    Byte(b.Length);
                }
                else Head(b.Length, 0, -1, 0xda, 0xdb);
                s.Write(b, 0, b.Length);
            }

            private void Bin(byte[] b)
            {
                if (b.Length <= 0xff)
                {
                    Byte(0xc4);
                    Byte(b.Length);
                }
                else Head(b.Length, 0, -1, 0xc5, 0xc6);
                s.Write(b, 0, b.Length);
            }

            private void Ext(sbyte type, byte[] data)
            {
                int n = data.Length;
                if (n == 1) Byte(0xd4);
                else if (n == 2) Byte(0xd5);
                else if (n == 4) Byte(0xd6);
                else if (n == 8) Byte(0xd7);
                else if (n == 16) Byte(0xd8);
                else if (n <= 0xff)
                {
                    Byte(0xc7);
                    Byte(n);
                }
                else Head(n, 0, -1, 0xc8, 0xc9);
                Byte((byte)type);
                s.Write(data, 0, n);
            }

            private void Floats(sbyte type, params float[] f)
            {
                var b = new byte[f.Length * 4];
                for (int i = 0; i < f.Length; i++) BinaryPrimitives.WriteSingleLittleEndian(b.AsSpan(i * 4), f[i]);
                Ext(type, b);
            }

            public void Value(object x, int depth)
            {
                if (depth > 64) throw new InvalidOperationException("msgpack: nested too deep (a loop?)");
                switch (x)
                {
                    case null:
                        Byte(0xc0);
                        return;
                    case bool b:
                        Byte(b ? 0xc3 : 0xc2);
                        return;
                    case string str:
                        Str(str);
                        return;
                    case char c:
                        Str(c.ToString());
                        return;
                    case byte[] bytes:
                        Bin(bytes);
                        return;
                    case sbyte or short or int or long:
                        Int(Convert.ToInt64(x));
                        return;
                    case byte or ushort or uint or ulong:
                        UInt(Convert.ToUInt64(x));
                        return;
                    case float f:
                        Byte(0xca);
                        BE(BitConverter.SingleToUInt32Bits(f), 4);
                        return;
                    case double d:
                        Byte(0xcb);
                        BE(BitConverter.DoubleToUInt64Bits(d), 8);
                        return;
                    case decimal m:
                        Value((double)m, depth);
                        return;
                    case Enum e:
                        Int(Convert.ToInt64(e));
                        return;
                    case Vector2 v:
                        Floats(ExtVector2, v.X, v.Y);
                        return;
                    case Vector3 v:
                        Floats(ExtVector2 + 1, v.X, v.Y, v.Z);
                        return;
                    case Vector4 v:
                        Floats(ExtVector2 + 2, v.X, v.Y, v.Z, v.W);
                        return;
                    case Quaternion q:
                        Floats(ExtVector2 + 3, q.X, q.Y, q.Z, q.W);
                        return;
                    case Delegate fn:
                        Ext(ExtFuncRef, Encoding.UTF8.GetBytes(Resource.Current.RefOf(fn)));
                        return;
                    case Player p:
#if CLIENT
                        Int(p.Handle);
#else
                        Value(Resource.Src(p.Handle), depth);
#endif
                        return;
                    case Entity ent:
                        Int(ent.Handle);
                        return;
                    case InputArgument ia:
                        Value(ia.Value, depth);
                        return;
                    case IDictionary<string, object> map:
                        Map(map.Count);
                        foreach (KeyValuePair<string, object> kv in map)
                        {
                            Str(kv.Key);
                            Value(kv.Value, depth + 1);
                        }
                        return;
                    case IDictionary dict:
                    {
                        Map(dict.Count);
                        foreach (DictionaryEntry kv in dict)
                        {
                            Value(kv.Key, depth + 1);
                            Value(kv.Value, depth + 1);
                        }
                        return;
                    }
                    case IEnumerable seq:
                    {
                        var items = new List<object>();
                        foreach (object o in seq) items.Add(o);
                        Array(items.Count);
                        foreach (object o in items) Value(o, depth + 1);
                        return;
                    }
                }
                Type t = x.GetType();
                var members = new List<KeyValuePair<string, object>>();
                foreach (PropertyInfo p in t.GetProperties(BindingFlags.Public | BindingFlags.Instance))
                    if (p.CanRead && p.GetIndexParameters().Length == 0) members.Add(new KeyValuePair<string, object>(p.Name, p.GetValue(x)));
                foreach (FieldInfo fi in t.GetFields(BindingFlags.Public | BindingFlags.Instance))
                    members.Add(new KeyValuePair<string, object>(fi.Name, fi.GetValue(x)));
                Map(members.Count);
                foreach (KeyValuePair<string, object> kv in members)
                {
                    Str(kv.Key);
                    Value(kv.Value, depth + 1);
                }
            }
        }

        public static List<object> UnpackArgs(byte[] b)
        {
            if (b == null || b.Length == 0) return new List<object>();
            object v = new Reader(b).Value(0);
            return v as List<object> ?? new List<object> { v };
        }

        public static object Unpack(byte[] b) => b == null || b.Length == 0 ? null : new Reader(b).Value(0);

        private sealed class Reader
        {
            private readonly byte[] b;
            private int at;

            public Reader(byte[] b) => this.b = b;

            private ReadOnlySpan<byte> Take(int n)
            {
                if (n < 0 || at + n > b.Length) throw new InvalidOperationException("msgpack: cut short");
                var s = new ReadOnlySpan<byte>(b, at, n);
                at += n;
                return s;
            }

            private int U8() => Take(1)[0];
            private int U16() => BinaryPrimitives.ReadUInt16BigEndian(Take(2));
            private long U32() => BinaryPrimitives.ReadUInt32BigEndian(Take(4));

            private static object Small(long v) => v >= int.MinValue && v <= int.MaxValue ? (object)(int)v : v;

            public object Value(int depth)
            {
                if (depth > 64) throw new InvalidOperationException("msgpack: nested too deep");
                int c = U8();
                if (c <= 0x7f) return c;
                if (c >= 0xe0) return c - 256;
                if ((c & 0xf0) == 0x80) return Map(c & 0x0f, depth);
                if ((c & 0xf0) == 0x90) return Array(c & 0x0f, depth);
                if ((c & 0xe0) == 0xa0) return Str(c & 0x1f);
                switch (c)
                {
                    case 0xc0: return null;
                    case 0xc2: return false;
                    case 0xc3: return true;
                    case 0xc4: return Take(U8()).ToArray();
                    case 0xc5: return Take(U16()).ToArray();
                    case 0xc6: return Take((int)U32()).ToArray();
                    case 0xc7: return Ext(U8());
                    case 0xc8: return Ext(U16());
                    case 0xc9: return Ext((int)U32());
                    case 0xca: return BinaryPrimitives.ReadSingleBigEndian(Take(4));
                    case 0xcb: return BinaryPrimitives.ReadDoubleBigEndian(Take(8));
                    case 0xcc: return U8();
                    case 0xcd: return U16();
                    case 0xce: return Small(U32());
                    case 0xcf:
                    {
                        ulong u = BinaryPrimitives.ReadUInt64BigEndian(Take(8));
                        return u <= long.MaxValue ? Small((long)u) : u;
                    }
                    case 0xd0: return (int)(sbyte)U8();
                    case 0xd1: return (int)BinaryPrimitives.ReadInt16BigEndian(Take(2));
                    case 0xd2: return BinaryPrimitives.ReadInt32BigEndian(Take(4));
                    case 0xd3: return Small(BinaryPrimitives.ReadInt64BigEndian(Take(8)));
                    case 0xd4: return Ext(1);
                    case 0xd5: return Ext(2);
                    case 0xd6: return Ext(4);
                    case 0xd7: return Ext(8);
                    case 0xd8: return Ext(16);
                    case 0xd9: return Str(U8());
                    case 0xda: return Str(U16());
                    case 0xdb: return Str((int)U32());
                    case 0xdc: return Array(U16(), depth);
                    case 0xdd: return Array((int)U32(), depth);
                    case 0xde: return Map(U16(), depth);
                    case 0xdf: return Map((int)U32(), depth);
                }
                throw new InvalidOperationException($"msgpack: unknown type 0x{c:x2}");
            }

            private string Str(int n) => Encoding.UTF8.GetString(Take(n));

            private List<object> Array(int n, int depth)
            {
                var l = new List<object>(Math.Min(n, 1024));
                for (int i = 0; i < n; i++) l.Add(Value(depth + 1));
                return l;
            }

            private ExpandoObject Map(int n, int depth)
            {
                var o = new ExpandoObject();
                IDictionary<string, object> d = o;
                for (int i = 0; i < n; i++)
                {
                    object k = Value(depth + 1);
                    object v = Value(depth + 1);
                    if (k != null) d[Convert.ToString(k, System.Globalization.CultureInfo.InvariantCulture)] = v;
                }
                return o;
            }

            private object Ext(int n)
            {
                sbyte type = (sbyte)U8();
                byte[] data = Take(n).ToArray();
                if (type == ExtFuncRef) return Resource.Current.RefFunction(Encoding.UTF8.GetString(data));
                if (type >= ExtVector2 && type <= ExtVector2 + 3)
                {
                    float F(int i) => i * 4 + 4 <= data.Length ? BinaryPrimitives.ReadSingleLittleEndian(data.AsSpan(i * 4)) : 0f;
                    switch (type - ExtVector2)
                    {
                        case 0: return new Vector2(F(0), F(1));
                        case 1: return new Vector3(F(0), F(1), F(2));
                        case 2: return new Vector4(F(0), F(1), F(2), F(3));
                        default: return new Quaternion(F(0), F(1), F(2), F(3));
                    }
                }
                return null;
            }
        }
    }
}
