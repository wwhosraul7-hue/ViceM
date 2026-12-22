using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Vimp.Runtime;

namespace CitizenFX.Core
{
    public class Player
    {
        internal Player(string handle) => Handle = handle;

        public string Handle { get; }

        private object Src => Resource.Src(Handle);

        public string Name => Natives.Get<string>("GetPlayerName", Src);

        public int Ping => Natives.Get<int>("GetPlayerPing", Src);

        public int LastMsg => Natives.Get<int>("GetPlayerLastMsg", Src);

        public string EndPoint => Natives.Get<string>("GetPlayerEndpoint", Src);

        public IdentifierCollection Identifiers => new IdentifierCollection(this);

        public Ped Character => new Ped(Natives.Get<int>("GetPlayerPed", Src));

        public StateBag State => new StateBag("player:" + Handle);

        public void Drop(string reason) => Natives.Call("DropPlayer", Src, reason);

        public void TriggerEvent(string eventName, params object[] args) => BaseScript.TriggerClientEvent(this, eventName, args);

        public void TriggerLatentEvent(string eventName, int bytesPerSecond, params object[] args) =>
            BaseScript.TriggerLatentClientEvent(this, eventName, bytesPerSecond, args);

        public override bool Equals(object obj) => obj is Player p && p.Handle == Handle;

        public override int GetHashCode() => Handle.GetHashCode();

        public override string ToString() => Handle;
    }

    public class IdentifierCollection : IEnumerable<string>
    {
        private readonly Player player;

        internal IdentifierCollection(Player player) => this.player = player;

        private List<string> All()
        {
            object list = Natives.Get<object>("GetPlayerIdentifiers", Resource.Src(player.Handle));
            return list is IEnumerable e && !(list is string) ? e.Cast<object>().Select(o => Convert.ToString(o, CultureInfo.InvariantCulture)).ToList() : new List<string>();
        }

        public string this[string type] =>
            All().FirstOrDefault(i => i.Split(':')[0].Equals(type, StringComparison.OrdinalIgnoreCase))?.Split(new[] { ':' }, 2).Last();

        public IEnumerator<string> GetEnumerator() => All().GetEnumerator();

        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
    }

    public class PlayerList : IEnumerable<Player>
    {
        public Player this[int netId] => new Player(netId.ToString(CultureInfo.InvariantCulture));

        public Player this[string name] => this.FirstOrDefault(p => p.Name == name);

        public IEnumerator<Player> GetEnumerator()
        {
            object ids = Natives.Get<object>("GetPlayers");
            var list = ids is IEnumerable e && !(ids is string) ? e.Cast<object>().ToList() : new List<object>();
            return list.Select(i => new Player(Convert.ToString(i, CultureInfo.InvariantCulture))).GetEnumerator();
        }

        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
    }
}
