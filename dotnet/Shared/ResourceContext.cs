using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.Loader;

namespace Vimp.Host
{
    internal sealed class ResourceContext : AssemblyLoadContext
    {
        private readonly List<string> folders = new List<string>();
        private readonly Func<string, byte[]> file;
        private readonly Dictionary<string, Assembly> libraries = new Dictionary<string, Assembly>(StringComparer.OrdinalIgnoreCase);

        public Assembly Runtime { get; }

        public ResourceContext(string name, string dir, Func<string, byte[]> file = null) : base("vimp:" + name, isCollectible: true)
        {
            this.file = file;
            AddFolder(dir);
            Runtime = LoadFromAssemblyPath(typeof(ResourceContext).Assembly.Location);
        }

        public void AddFolder(string dir)
        {
            if (!string.IsNullOrEmpty(dir) && !folders.Contains(dir)) folders.Add(dir);
        }

        protected override Assembly Load(AssemblyName name)
        {
            if (name.Name == "CitizenFX.Core.Server" || name.Name == "CitizenFX.Core.Client" || name.Name == "CitizenFX.Core") return Runtime;
            if (libraries.TryGetValue(name.Name, out Assembly known)) return known;
            foreach (string dir in folders)
            {
                string file = Path.Combine(dir, name.Name + ".dll");
                if (!File.Exists(file)) continue;
                string pdb = Path.ChangeExtension(file, ".pdb");
                using var dll = new MemoryStream(File.ReadAllBytes(file));
                using MemoryStream symbols = File.Exists(pdb) ? new MemoryStream(File.ReadAllBytes(pdb)) : null;
                Assembly a = LoadFromStream(dll, symbols);
                libraries[name.Name] = a;
                return a;
            }
            byte[] shipped = file?.Invoke(name.Name + ".dll");
            if (shipped != null && shipped.Length > 0)
            {
                using var dll = new MemoryStream(shipped);
                Assembly a = LoadFromStream(dll);
                libraries[name.Name] = a;
                return a;
            }
            return null;
        }
    }
}
