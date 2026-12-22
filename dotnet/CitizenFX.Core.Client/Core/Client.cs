using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Threading.Tasks;
using Vimp.Runtime;

namespace CitizenFX.Core
{
    public class Player
    {
        public Player(int handle) => Handle = handle;

        public int Handle { get; }

        public int ServerId => Natives.Get<int>("GetPlayerServerId", Handle);

        public string Name => Natives.Get<string>("GetPlayerName", Handle);

        public Ped Character => new Ped(Natives.Get<int>("GetPlayerPed", Handle));

        public bool IsDead => Natives.Get<bool>("IsPlayerDead", Handle);

        public bool IsTalking => Natives.Get<bool>("NetworkIsPlayerTalking", Handle);

        public StateBag State => new StateBag("player:" + ServerId.ToString(CultureInfo.InvariantCulture));

        public override bool Equals(object obj) => obj is Player p && p.Handle == Handle;

        public override int GetHashCode() => Handle;

        public override string ToString() => Handle.ToString(CultureInfo.InvariantCulture);
    }

    public class PlayerList : IEnumerable<Player>
    {
        public Player this[int netId]
        {
            get
            {
                int index = Natives.Get<int>("GetPlayerFromServerId", netId);
                return index < 0 ? null : new Player(index);
            }
        }

        public Player this[string name] => this.FirstOrDefault(p => p.Name == name);

        public IEnumerator<Player> GetEnumerator()
        {
            object list = Natives.Get<object>("GetActivePlayers");
            var players = list is IEnumerable e && !(list is string)
                ? e.Cast<object>().Select(o => new Player(Convert.ToInt32(o, CultureInfo.InvariantCulture))).ToList()
                : new List<Player>();
            return players.GetEnumerator();
        }

        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
    }

    public struct Model
    {
        private readonly object key;

        public Model(string name) => key = name;

        public Model(uint hash) => key = hash;

        public Model(ulong hash) => key = hash;

        public Model(int hash) => key = unchecked((uint)hash);

        public int Hash => key is string s ? unchecked((int)Natives.Get<uint>("GetHashKey", s)) : unchecked((int)Hash64);

        // The actual GTA VI model key; Hash remains the legacy 32-bit view.
        public ulong Hash64 => key is string s ? Natives.Get<ulong>("GetModelKey", s) : Convert.ToUInt64(key, CultureInfo.InvariantCulture);

        internal object Key => key ?? 0;

        public bool IsValid => Natives.Get<bool>("IsModelValid", Key);

        public bool IsLoaded => Natives.Get<bool>("HasModelLoaded", Key);

        public void Request() => Natives.Call("RequestModel", Key, false);

        public async Task<bool> Request(int timeout)
        {
            Request();
            long until = Environment.TickCount64 + timeout;
            while (!IsLoaded)
            {
                if (Environment.TickCount64 > until) return false;
                await BaseScript.Delay(0);
            }
            return true;
        }

        public void MarkAsNoLongerNeeded() => Natives.Call("SetModelAsNoLongerNeeded", Key);

        public static implicit operator Model(string name) => new Model(name);

        public static implicit operator Model(uint hash) => new Model(hash);

        public static implicit operator Model(int hash) => new Model(hash);

        public override string ToString() => Convert.ToString(Key, CultureInfo.InvariantCulture);
    }

    public abstract class PoolObject
    {
        protected PoolObject(int handle) => Handle = handle;

        public int Handle { get; protected set; }

        public abstract bool Exists();

        public abstract void Delete();
    }

    public class Entity : PoolObject, IEquatable<Entity>
    {
        public Entity(int handle) : base(handle)
        {
        }

        public Vector3 Position
        {
            get => Natives.Get<Vector3>("GetEntityCoords", Handle, false);
            set => Natives.Call("SetEntityCoords", Handle, value, false, false, false, false, 0f);
        }

        public Vector3 Rotation
        {
            get => Natives.Get<Vector3>("GetEntityRotation", Handle, 2);
            set => Natives.Call("SetEntityRotation", Handle, value, 2, true);
        }

        public float Heading
        {
            get => Natives.Get<float>("GetEntityHeading", Handle);
            set => Natives.Call("SetEntityHeading", Handle, value);
        }

        public int Health
        {
            get => Natives.Get<int>("GetEntityHealth", Handle);
            set => Natives.Call("SetEntityHealth", Handle, value);
        }

        public int MaxHealth => Natives.Get<int>("GetEntityMaxHealth", Handle);

        public bool IsDead => Natives.Get<bool>("IsEntityDead", Handle);

        public bool IsAlive => !IsDead;

        public Model Model => new Model(CitizenFX.Core.Native.API.GetEntityModelKey(Handle));

        public int NetworkId => Natives.Get<int>("NetworkGetNetworkIdFromEntity", Handle);

        public Player Owner => new Player(Natives.Get<int>("NetworkGetEntityOwner", Handle));

        public bool IsVisible
        {
            get => Natives.Get<bool>("IsEntityVisible", Handle);
            set => Natives.Call("SetEntityVisible", Handle, value);
        }

        public bool IsPositionFrozen
        {
            set => Natives.Call("FreezeEntityPosition", Handle, value);
        }

        public override bool Exists() => Handle != 0 && Natives.Get<bool>("DoesEntityExist", Handle);

        public override void Delete()
        {
            Natives.Call("DeleteEntity", Handle);
            Handle = 0;
        }

        public static Entity FromHandle(int handle)
        {
            if (handle == 0 || !Natives.Get<bool>("DoesEntityExist", handle)) return null;
            if (Natives.Get<bool>("IsEntityAPed", handle)) return new Ped(handle);
            if (Natives.Get<bool>("IsEntityAVehicle", handle)) return new Vehicle(handle);
            return new Prop(handle);
        }

        public static Entity FromNetworkId(int networkId) => FromHandle(Natives.Get<int>("NetworkGetEntityFromNetworkId", networkId));

        public bool Equals(Entity other) => other is not null && other.Handle == Handle;

        public override bool Equals(object obj) => obj is Entity e && Equals(e);

        public override int GetHashCode() => Handle;

        public static bool operator ==(Entity a, Entity b) => a is null ? b is null : a.Equals(b);

        public static bool operator !=(Entity a, Entity b) => !(a == b);
    }

    public class Ped : Entity
    {
        public Ped(int handle) : base(handle)
        {
        }

        public Vehicle CurrentVehicle
        {
            get
            {
                int v = Natives.Get<int>("GetVehiclePedIsIn", Handle, false);
                return v == 0 ? null : new Vehicle(v);
            }
        }

        public bool IsInVehicle() => CurrentVehicle != null;

        public void SetIntoVehicle(Vehicle vehicle, int seat) => Natives.Call("SetPedIntoVehicle", Handle, vehicle.Handle, seat);
    }

    public class Vehicle : Entity
    {
        public Vehicle(int handle) : base(handle)
        {
        }

        public Ped GetPedOnSeat(int seat)
        {
            int p = Natives.Get<int>("GetPedInVehicleSeat", Handle, seat);
            return p == 0 ? null : new Ped(p);
        }

        public Ped Driver => GetPedOnSeat(-1);
    }

    public class Prop : Entity
    {
        public Prop(int handle) : base(handle)
        {
        }
    }

    public static class Game
    {
        public static Player Player => new Player(Natives.Get<int>("PlayerId"));

        public static Ped PlayerPed => new Ped(Natives.Get<int>("PlayerPedId"));

        public static int GameTime => Natives.Get<int>("GetGameTimer");

        public static bool IsPaused => Natives.Get<bool>("IsPauseMenuActive");

        public static uint GenerateHash(string input) => Natives.Get<uint>("GetHashKey", input);
    }

    public static class World
    {
        public static async Task<Vehicle> CreateVehicle(Model model, Vector3 position, float heading = 0f)
        {
            List<object> r = await Resource.Current.CallAsync("CreateVehicle", model.Key, position.X, position.Y, position.Z, heading);
            int handle = r.Count > 0 ? (int)Conv.To(r[0], typeof(int)) : 0;
            return handle == 0 ? null : new Vehicle(handle);
        }

        public static float? GetGroundHeight(Vector3 position)
        {
            List<object> r = Resource.Current.Call("GetGroundZFor_3dCoord", position.X, position.Y, position.Z);
            return r.Count > 1 && (bool)Conv.To(r[0], typeof(bool)) ? (float)Conv.To(r[1], typeof(float)) : (float?)null;
        }
    }
}
