using System;
using Vimp.Runtime;

namespace CitizenFX.Core
{
    public class Entity : IEquatable<Entity>
    {
        protected internal Entity(int handle) => Handle = handle;

        public int Handle { get; protected set; }

        public int NetworkId => Natives.Get<int>("NetworkGetNetworkIdFromEntity", Handle);

        public Vector3 Position
        {
            get => Natives.Get<Vector3>("GetEntityCoords", Handle);
            set => Natives.Call("SetEntityCoords", Handle, value.X, value.Y, value.Z, false, false, false, false);
        }

        public int RoutingBucket
        {
            get => Natives.Get<int>("GetEntityRoutingBucket", Handle);
            set => Natives.Call("SetEntityRoutingBucket", Handle, value);
        }

        public StateBag State => new StateBag("entity:" + Handle);

        public bool Exists() => Natives.Get<bool>("DoesEntityExist", Handle);

        public void Delete() => Natives.Call("DeleteEntity", Handle);

        public static Entity FromHandle(int handle) => handle == 0 ? null : new Entity(handle);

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
    }

    public class Vehicle : Entity
    {
        public Vehicle(int handle) : base(handle)
        {
        }
    }

    public class Prop : Entity
    {
        public Prop(int handle) : base(handle)
        {
        }
    }
}
