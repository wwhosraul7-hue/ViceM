using System;
using System.Collections.Generic;
using CitizenFX.Core;
using Vimp.Runtime;

namespace CitizenFX.Core.Native
{
    public static partial class API
    {
        private static T Get<T>(string name, params object[] args)
        {
            List<object> r = Resource.Current.Call(name, args);
            return r.Count > 0 ? (T)Conv.To(r[0], typeof(T)) : (T)Conv.Default(typeof(T));
        }

        private static void Run(string name, params object[] args) => Resource.Current.Call(name, args);

        private static object P(string playerSrc) => Resource.Src(playerSrc);

        public static string GetPlayerName(string playerSrc) => Get<string>("GetPlayerName", P(playerSrc));
        public static void DropPlayer(string playerSrc, string reason) => Run("DropPlayer", P(playerSrc), reason);
        public static void TempBanPlayer(string playerSrc, string reason) => Run("TempBanPlayer", P(playerSrc), reason);
        public static bool DoesPlayerExist(string playerSrc) => Get<bool>("DoesPlayerExist", P(playerSrc));
        public static int GetNumPlayerIndices() => Get<int>("GetNumPlayerIndices");
        public static string GetPlayerFromIndex(int index) => Get<string>("GetPlayerFromIndex", index);
        public static int GetNumPlayerIdentifiers(string playerSrc) => Get<int>("GetNumPlayerIdentifiers", P(playerSrc));
        public static string GetPlayerIdentifier(string playerSrc, int identifier) => Get<string>("GetPlayerIdentifier", P(playerSrc), identifier);
        public static string GetPlayerIdentifierByType(string playerSrc, string identifierType) => Get<string>("GetPlayerIdentifierByType", P(playerSrc), identifierType);
        public static int GetNumPlayerTokens(string playerSrc) => Get<int>("GetNumPlayerTokens", P(playerSrc));
        public static string GetPlayerToken(string playerSrc, int index) => Get<string>("GetPlayerToken", P(playerSrc), index);
        public static int GetPlayerPing(string playerSrc) => Get<int>("GetPlayerPing", P(playerSrc));
        public static string GetPlayerEndpoint(string playerSrc) => Get<string>("GetPlayerEndpoint", P(playerSrc));
        public static int GetPlayerLastMsg(string playerSrc) => Get<int>("GetPlayerLastMsg", P(playerSrc));
        public static string GetPlayerGuid(string playerSrc) => Get<string>("GetPlayerGuid", P(playerSrc));
        public static int GetPlayerPed(string playerSrc) => Get<int>("GetPlayerPed", P(playerSrc));
        public static int GetPlayerRoutingBucket(string playerSrc) => Get<int>("GetPlayerRoutingBucket", P(playerSrc));
        public static void SetPlayerRoutingBucket(string playerSrc, int bucket) => Run("SetPlayerRoutingBucket", P(playerSrc), bucket);
        public static string GetPlayerFromStateBagName(string bagName) => Get<string>("GetPlayerFromStateBagName", bagName);
        public static bool IsPlayerAceAllowed(string playerSrc, string @object) => Get<bool>("IsPlayerAceAllowed", P(playerSrc), @object);
        public static bool IsAceAllowed(string @object) => Get<bool>("IsAceAllowed", @object);
        public static bool IsPrincipalAceAllowed(string principal, string @object) => Get<bool>("IsPrincipalAceAllowed", principal, @object);
        public static bool MumbleIsPlayerMuted(int playerSrc) => Get<bool>("MumbleIsPlayerMuted", playerSrc);
        public static void MumbleSetPlayerMuted(int playerSrc, bool toggle) => Run("MumbleSetPlayerMuted", playerSrc, toggle);

        public static bool DoesEntityExist(int entity) => Get<bool>("DoesEntityExist", entity);
        public static Vector3 GetEntityCoords(int entity) => Get<Vector3>("GetEntityCoords", entity);
        public static float GetEntityHeading(int entity) => Get<float>("GetEntityHeading", entity);
        // Compatibility with existing compiled CitizenFX resources: keep this 32-bit signature.
        public static uint GetEntityModel(int entity) => Get<uint>("GetEntityModel", entity);
        public static ulong GetEntityModelKey(int entity) => Get<ulong>("GetEntityModel", entity);
        public static int GetEntityType(int entity) => Get<int>("GetEntityType", entity);
        public static int GetEntityHealth(int entity) => Get<int>("GetEntityHealth", entity);
        public static bool IsPedAPlayer(int ped) => Get<bool>("IsPedAPlayer", ped);
        public static uint GetSelectedPedWeapon(int ped) => Get<uint>("GetSelectedPedWeapon", ped);
        public static int GetVehiclePedIsIn(int ped, bool lastVehicle) => Get<int>("GetVehiclePedIsIn", ped, lastVehicle);
        public static int GetPedInVehicleSeat(int vehicle, int seatIndex) => Get<int>("GetPedInVehicleSeat", vehicle, seatIndex);
        public static int NetworkGetEntityOwner(int entity) => Get<int>("NetworkGetEntityOwner", entity);
        public static Vector3 GetEntityRotation(int entity) => Get<Vector3>("GetEntityRotation", entity);
        public static Vector3 GetEntityVelocity(int entity) => Get<Vector3>("GetEntityVelocity", entity);
        public static float GetEntitySpeed(int entity) => Get<float>("GetEntitySpeed", entity);
        public static bool IsPedInAnyVehicle(int ped) => Get<bool>("IsPedInAnyVehicle", ped);
        public static bool IsPedRagdoll(int ped) => Get<bool>("IsPedRagdoll", ped);
        public static uint GetPedCauseOfDeath(int ped) => Get<uint>("GetPedCauseOfDeath", ped);
        public static int GetPedSourceOfDeath(int ped) => Get<int>("GetPedSourceOfDeath", ped);
        public static float GetVehicleEngineHealth(int vehicle) => Get<float>("GetVehicleEngineHealth", vehicle);
        public static float GetVehicleBodyHealth(int vehicle) => Get<float>("GetVehicleBodyHealth", vehicle);
        public static int GetVehicleDoorStatus(int vehicle, int doorIndex) => Get<int>("GetVehicleDoorStatus", vehicle, doorIndex);
        public static int GetVehicleDoorLockStatus(int vehicle) => Get<int>("GetVehicleDoorLockStatus", vehicle);
        public static bool IsVehicleTyreBurst(int vehicle, int wheelID, bool completely) => Get<bool>("IsVehicleTyreBurst", vehicle, wheelID, completely);
        public static bool IsVehicleSirenOn(int vehicle) => Get<bool>("IsVehicleSirenOn", vehicle);

        public static bool GetVehicleLightsState(int vehicle, ref bool lightsOn, ref bool highbeamsOn)
        {
            List<object> r = Resource.Current.Call("GetVehicleLightsState", vehicle);
            lightsOn = r.Count > 1 && (bool)Conv.To(r[1], typeof(bool));
            highbeamsOn = r.Count > 2 && (bool)Conv.To(r[2], typeof(bool));
            return r.Count > 0 && (bool)Conv.To(r[0], typeof(bool));
        }

        public static int GetEntityRoutingBucket(int entity) => Get<int>("GetEntityRoutingBucket", entity);
        public static void SetEntityRoutingBucket(int entity, int bucket) => Run("SetEntityRoutingBucket", entity, bucket);
        public static int NetworkGetEntityFromNetworkId(int netId) => Get<int>("NetworkGetEntityFromNetworkId", netId);
        public static int NetworkGetNetworkIdFromEntity(int entity) => Get<int>("NetworkGetNetworkIdFromEntity", entity);
        public static int GetEntityFromStateBagName(string bagName) => Get<int>("GetEntityFromStateBagName", bagName);
        public static int GetEntityHandleFromStateBagName(string bagName) => Get<int>("GetEntityHandleFromStateBagName", bagName);
        public static string GetEntityStateBagNameFromHandle(int entity) => Get<string>("GetEntityStateBagNameFromHandle", entity);
        public static object GetGamePool(string poolName) => Get<object>("GetGamePool", poolName);
        public static object GetAllPeds() => Get<object>("GetAllPeds");
        public static object GetAllVehicles() => Get<object>("GetAllVehicles");

        public static string GetConvar(string varName, string default_) => Get<string>("GetConvar", varName, default_);
        public static int GetConvarInt(string varName, int default_) => Get<int>("GetConvarInt", varName, default_);
        public static float GetConvarFloat(string varName, float default_) => Get<float>("GetConvarFloat", varName, default_);
        public static bool GetConvarBool(string varName, bool default_) => Get<bool>("GetConvarBool", varName, default_);
        public static void SetConvar(string varName, string value) => Run("SetConvar", varName, value);
        public static void SetGameType(string gametypeName) => Run("SetGameType", gametypeName);
        public static void SetMapName(string mapName) => Run("SetMapName", mapName);
        public static void SetConvarReplicated(string varName, string value) => Run("SetConvarReplicated", varName, value);
        public static void SetConvarServerInfo(string varName, string value) => Run("SetConvarServerInfo", varName, value);
        public static int AddConvarChangeListener(string conVarFilter, InputArgument handler) => Get<int>("AddConvarChangeListener", conVarFilter, handler);
        public static void RemoveConvarChangeListener(int cookie) => Run("RemoveConvarChangeListener", cookie);
        public static void ExecuteCommand(string commandString) => Run("ExecuteCommand", commandString);

        public static void RegisterCommand(string commandName, InputArgument handler, bool restricted) => Run("RegisterCommand", commandName, handler, restricted);

        public static object GetRegisteredCommands() => Get<object>("GetRegisteredCommands");

        public static void CancelEvent() => Run("CancelEvent");
        public static bool WasEventCanceled() => Get<bool>("WasEventCanceled");
        public static string GetInvokingResource() => Get<string>("GetInvokingResource");

        public static string GetCurrentResourceName() => Resource.Current.Name;
        public static int GetNumResources() => Get<int>("GetNumResources");
        public static string GetResourceByFindIndex(int findIndex) => Get<string>("GetResourceByFindIndex", findIndex);
        public static string GetResourceState(string resourceName) => Get<string>("GetResourceState", resourceName);
        public static string GetResourcePath(string resourceName) => Get<string>("GetResourcePath", resourceName);
        public static int GetNumResourceMetadata(string resourceName, string metadataKey) => Get<int>("GetNumResourceMetadata", resourceName, metadataKey);
        public static string GetResourceMetadata(string resourceName, string metadataKey, int index) => Get<string>("GetResourceMetadata", resourceName, metadataKey, index);
        public static string LoadResourceFile(string resourceName, string fileName) => Get<string>("LoadResourceFile", resourceName, fileName);
        public static bool SaveResourceFile(string resourceName, string fileName, string data, int dataLength) => Get<bool>("SaveResourceFile", resourceName, fileName, data, dataLength);

        public static void SetResourceKvp(string key, string value) => Run("SetResourceKvp", key, value);
        public static void SetResourceKvpInt(string key, int value) => Run("SetResourceKvpInt", key, value);
        public static void SetResourceKvpFloat(string key, float value) => Run("SetResourceKvpFloat", key, value);
        public static void SetResourceKvpNoSync(string key, string value) => Run("SetResourceKvpNoSync", key, value);
        public static void SetResourceKvpIntNoSync(string key, int value) => Run("SetResourceKvpIntNoSync", key, value);
        public static void SetResourceKvpFloatNoSync(string key, float value) => Run("SetResourceKvpFloatNoSync", key, value);
        public static string GetResourceKvpString(string key) => Get<string>("GetResourceKvpString", key);
        public static int GetResourceKvpInt(string key) => Get<int>("GetResourceKvpInt", key);
        public static float GetResourceKvpFloat(string key) => Get<float>("GetResourceKvpFloat", key);
        public static void DeleteResourceKvp(string key) => Run("DeleteResourceKvp", key);
        public static void DeleteResourceKvpNoSync(string key) => Run("DeleteResourceKvpNoSync", key);
        public static void FlushResourceKvp() => Run("FlushResourceKvp");
        public static int StartFindKvp(string prefix) => Get<int>("StartFindKvp", prefix);
        public static string FindKvp(int handle) => Get<string>("FindKvp", handle);
        public static void EndFindKvp(int handle) => Run("EndFindKvp", handle);

        public static void SetStateBagValue(string bagName, string keyName, string valueData, int valueLength, bool replicated) =>
            Run("SetStateBagValue", bagName, keyName, valueData, valueLength, replicated);
        public static bool StateBagHasKey(string bagName, string key) => Get<bool>("StateBagHasKey", bagName, key);
        public static object GetStateBagKeys(string bagName) => Get<object>("GetStateBagKeys", bagName);
        public static int AddStateBagChangeHandler(string keyFilter, string bagFilter, InputArgument handler) => Get<int>("AddStateBagChangeHandler", keyFilter, bagFilter, handler);
        public static void RemoveStateBagChangeHandler(int cookie) => Run("RemoveStateBagChangeHandler", cookie);

        public static int GetGameTimer() => Get<int>("GetGameTimer");
        /// <summary>VI:MP extension: the server's clock in ms (since vimp-server started), the one every client
        /// follows. Never null here; the type matches the client's.</summary>
        public static long? GetVimpServerTime()
        {
            List<object> r = Resource.Current.Call("GetVimpServerTime");
            return r.Count > 0 && r[0] != null ? Convert.ToInt64(r[0]) : null;
        }
        public static void ProfilerEnterScope(string scopeName) => Run("ProfilerEnterScope", scopeName);
        public static void ProfilerExitScope() => Run("ProfilerExitScope");
        public static bool ProfilerIsRecording() => Get<bool>("ProfilerIsRecording");
        public static uint GetHashKey(string model) => Get<uint>("GetHashKey", model);
        public static string GetGameName() => Get<string>("GetGameName");
        public static int GetGameBuildNumber() => Get<int>("GetGameBuildNumber");
        public static bool IsDuplicityVersion() => Get<bool>("IsDuplicityVersion");
        public static int GetInstanceId() => Get<int>("GetInstanceId");
        public static string GetHostId() => Get<string>("GetHostId");
        public static void FlagServerAsPrivate(bool private_) => Run("FlagServerAsPrivate", private_);
        public static void RconPrint(string str) => Run("RconPrint", str);
    }
}
