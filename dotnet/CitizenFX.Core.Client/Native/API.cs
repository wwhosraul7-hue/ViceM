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

        public static void DeleteEntity(ref int entity)
        {
            Run("DeleteEntity", entity);
            entity = 0;
        }

        public static void DeleteObject(ref int obj)
        {
            Run("DeleteObject", obj);
            obj = 0;
        }

        public static void DeletePed(ref int ped)
        {
            Run("DeletePed", ped);
            ped = 0;
        }

        public static void DeleteVehicle(ref int vehicle)
        {
            Run("DeleteVehicle", vehicle);
            vehicle = 0;
        }

        public static void DisableControlAction(int padIndex, int control, bool disable) => Run("DisableControlAction", padIndex, control, disable);
        // Compatibility with existing compiled CitizenFX resources: keep this 32-bit signature.
        public static uint GetEntityModel(int entity) => Get<uint>("GetEntityModel", entity);
        public static ulong GetEntityModelKey(int entity) => Get<ulong>("GetEntityModel", entity);
        public static int GetGameTimer() => Get<int>("GetGameTimer");
        /// <summary>VI:MP extension: the server's clock in ms, the same moment on the server and every client. Here, the
        /// game's estimate from the pings; null until the server first answers.</summary>
        public static long? GetVimpServerTime()
        {
            List<object> r = Resource.Current.Call("GetVimpServerTime");
            return r.Count > 0 && r[0] != null ? Convert.ToInt64(r[0]) : null;
        }
        public static void ProfilerEnterScope(string scopeName) => Run("ProfilerEnterScope", scopeName);
        public static void ProfilerExitScope() => Run("ProfilerExitScope");
        public static bool ProfilerIsRecording() => Get<bool>("ProfilerIsRecording");
        public static uint GetHashKey(string hash) => Get<uint>("GetHashKey", hash);
        public static int GetPlayerPed(int playerId) => Get<int>("GetPlayerPed", playerId);
        public static bool IsPlayerDead(int player) => Get<bool>("IsPlayerDead", player);
        public static bool NetworkIsPlayerActive(int playerId) => Get<bool>("NetworkIsPlayerActive", playerId);
        public static void SetPlayerModel(int player, InputArgument model) => Run("SetPlayerModel", player, model);

        public static int PlayerId() => Get<int>("PlayerId");
        public static int GetPlayerServerId(int player) => Get<int>("GetPlayerServerId", player);
        public static int GetPlayerFromServerId(int serverId) => Get<int>("GetPlayerFromServerId", serverId);
        public static string GetPlayerName(int player) => Get<string>("GetPlayerName", player);
        public static object GetActivePlayers() => Get<object>("GetActivePlayers");
        public static bool NetworkIsPlayerConnected(int player) => Get<bool>("NetworkIsPlayerConnected", player);
        public static bool NetworkIsPlayerTalking(int player) => Get<bool>("NetworkIsPlayerTalking", player);
        public static bool NetworkIsSessionStarted() => Get<bool>("NetworkIsSessionStarted");
        public static int GetPlayerFromStateBagName(string bagName) => Get<int>("GetPlayerFromStateBagName", bagName);
        public static int GetEntityFromStateBagName(string bagName) => Get<int>("GetEntityFromStateBagName", bagName);
        public static int GetEntityHandleFromStateBagName(string bagName) => Get<int>("GetEntityHandleFromStateBagName", bagName);
        public static string GetEntityStateBagNameFromHandle(int entity) => Get<string>("GetEntityStateBagNameFromHandle", entity);
        public static int GetVehiclePedIsIn(int ped, bool lastVehicle) => Get<int>("GetVehiclePedIsIn", ped, lastVehicle);
        public static float? GetVehicleFuelLevel(int vehicle) => Get<float?>("GetVehicleFuelLevel", vehicle);
        public static bool TryGetVehicleFuelState(int vehicle, out float capacity, out float level, out float fraction)
        {
            capacity = level = fraction = 0f;
            var state = Get<IDictionary<string, float>>("GetVehicleFuelState", vehicle);
            return state != null && state.TryGetValue("capacity", out capacity) && state.TryGetValue("level", out level)
                && state.TryGetValue("fraction", out fraction);
        }
        public static bool SetVehicleFuelLevel(int vehicle, float litres) => Get<bool>("SetVehicleFuelLevel", vehicle, litres);
        public static bool SetVehicleFuelFraction(int vehicle, float fraction) => Get<bool>("SetVehicleFuelFraction", vehicle, fraction);
        public static int CreateVehicle(InputArgument modelHash, float x, float y, float z, float heading, bool isNetwork, bool netMissionEntity) =>
            throw new InvalidOperationException("the game makes a vehicle over a few frames here: use await World.CreateVehicle(model, position, heading)");
        public static void GiveWeaponToPed(int ped, InputArgument weaponHash, int ammoCount, bool isHidden, bool bForceInHand) =>
            Run("GiveWeaponToPed", ped, weaponHash, ammoCount, isHidden, bForceInHand);
        public static object GetPlayerOutfit() => Get<object>("GetPlayerOutfit");
        public static void SetPlayerOutfit(object outfit) => Run("SetPlayerOutfit", outfit);
        public static bool SetPedBodyShape(int ped, object controls) => Get<bool>("SetPedBodyShape", ped, controls);
        public static object GetPedBodyShape(int ped) => Get<object>("GetPedBodyShape", ped);
        public static object GetPedBodyControls(int ped) => Get<object>("GetPedBodyControls", ped);
        public static bool SetPedBodyScale(int ped, float scale) => Get<bool>("SetPedBodyScale", ped, scale);
        public static bool ResetPedBody(int ped) => Get<bool>("ResetPedBody", ped);
        public static int GetPlayerModelChangeState() => Get<int>("GetPlayerModelChangeState");
        public static bool GetGroundZFor_3dCoord(float x, float y, float z, ref float groundZ, bool ignoreWater)
        {
            List<object> r = Resource.Current.Call("GetGroundZFor_3dCoord", x, y, z);
            if (r.Count > 1) groundZ = (float)Conv.To(r[1], typeof(float));
            return r.Count > 0 && (bool)Conv.To(r[0], typeof(bool));
        }

        public static int GetGameBuildNumber() => unchecked((int)Get<uint>("GetGameBuildNumber"));
        public static string GetCurrentServerEndpoint() => Get<string>("GetCurrentServerEndpoint");
        public static string GetGameName() => Get<string>("GetGameName");
        public static bool IsDuplicityVersion() => false;
        public static bool IsPauseMenuActive() => Get<bool>("IsPauseMenuActive");

        /// <summary>Requests a game frame and returns its request ID. The callback receives (JPEG data URI, null)
        /// or (null, error) on the script thread. Stopping the resource discards outstanding requests.</summary>
        /// <param name="callback">Receives the data URI and error, in that order.</param>
        /// <param name="width">Maximum width in pixels. The image keeps its aspect ratio.</param>
        /// <param name="quality">JPEG quality greater than 0 and at most 1. Other values use 0.92.</param>
        /// <returns>A positive request ID, or zero when the queue is full.</returns>
        public static uint TakeVimpScreenshot(Action<string, string> callback, int width = 1280, double quality = 0.92)
        {
            ArgumentNullException.ThrowIfNull(callback);
            var options = new Dictionary<string, object> { ["width"] = width, ["quality"] = quality };
            var done = new RawFunction((_, args) =>
            {
                callback(args[0] as string, args[1] as string);
                return Resource.NoValue;
            }, once: true);
            return Get<uint>("TakeVimpScreenshot", options, done.AsDelegate());
        }

        public static int GetRenderingCam() => Get<int>("GetRenderingCam");
        public static void SetControlNormal(int padIndex, int control, float amount) => Run("SetControlNormal", padIndex, control, amount);
        public static void ExecuteCommand(string commandString) => Run("ExecuteCommand", commandString);
        public static void RegisterCommand(string commandName, InputArgument handler, bool restricted) => Run("RegisterCommand", commandName, handler, restricted);
        public static void RegisterKeyMapping(string commandString, string description, string defaultMapper, string defaultParameter) =>
            Run("RegisterKeyMapping", commandString, description, defaultMapper, defaultParameter);

        public static void TriggerEventInternal(string eventName, string eventPayload, int payloadLength) => Run("TriggerEventInternal", eventName, eventPayload, payloadLength);
        public static void TriggerServerEventInternal(string eventName, string eventPayload, int payloadLength) => Run("TriggerServerEventInternal", eventName, eventPayload, payloadLength);
        public static void TriggerLatentServerEventInternal(string eventName, string eventPayload, int payloadLength, int bps) =>
            Run("TriggerLatentServerEventInternal", eventName, eventPayload, payloadLength, bps);
        public static string GetInvokingResource() => Get<string>("GetInvokingResource");
        public static void CancelEvent() => Run("CancelEvent");
        public static bool WasEventCanceled() => Get<bool>("WasEventCanceled");

        public static string GetConvar(string varName, string default_) => Get<string>("GetConvar", varName, default_);
        public static int GetConvarInt(string varName, int default_) => Get<int>("GetConvarInt", varName, default_);
        public static float GetConvarFloat(string varName, float default_) => Get<float>("GetConvarFloat", varName, default_);
        public static bool GetConvarBool(string varName, bool default_) => Get<bool>("GetConvarBool", varName, default_);
        public static int AddConvarChangeListener(string conVarFilter, InputArgument handler) => Get<int>("AddConvarChangeListener", conVarFilter, handler);
        public static void RemoveConvarChangeListener(int cookie) => Run("RemoveConvarChangeListener", cookie);

        public static string GetCurrentResourceName() => Resource.Current.Name;
        public static int GetNumResources() => Get<int>("GetNumResources");
        public static string GetResourceByFindIndex(int findIndex) => Get<string>("GetResourceByFindIndex", findIndex);
        public static string GetResourceState(string resourceName) => Get<string>("GetResourceState", resourceName);
        public static string LoadResourceFile(string resourceName, string fileName) => Get<string>("LoadResourceFile", resourceName, fileName);
        public static string GetResourcePath(string resourceName) => Get<string>("GetResourcePath", resourceName);
        public static int GetInstanceId() => Get<int>("GetInstanceId");

        public static void SetResourceKvp(string key, string value) => Run("SetResourceKvp", key, value);
        public static void SetResourceKvpInt(string key, int value) => Run("SetResourceKvpInt", key, value);
        public static void SetResourceKvpFloat(string key, float value) => Run("SetResourceKvpFloat", key, value);
        public static void SetResourceKvpNoSync(string key, string value) => Run("SetResourceKvpNoSync", key, value);
        public static string GetResourceKvpString(string key) => Get<string>("GetResourceKvpString", key);
        public static int GetResourceKvpInt(string key) => Get<int>("GetResourceKvpInt", key);
        public static float GetResourceKvpFloat(string key) => Get<float>("GetResourceKvpFloat", key);
        public static void DeleteResourceKvp(string key) => Run("DeleteResourceKvp", key);

        public static object GetStateBagValue(string bagName, string key) => Get<object>("GetStateBagValue", bagName, key);
        public static void SetStateBagValue(string bagName, string keyName, string valueData, int valueLength, bool replicated) =>
            Run("SetStateBagValue", bagName, keyName, valueData, valueLength, replicated);
        public static bool StateBagHasKey(string bagName, string key) => Get<bool>("StateBagHasKey", bagName, key);
        public static int AddStateBagChangeHandler(string keyFilter, string bagFilter, InputArgument handler) =>
            Get<int>("AddStateBagChangeHandler", keyFilter, bagFilter, handler);
        public static void RemoveStateBagChangeHandler(int cookie) => Run("RemoveStateBagChangeHandler", cookie);

        public static int NetworkGetNetworkIdFromEntity(int entity) => Get<int>("NetworkGetNetworkIdFromEntity", entity);
        public static int NetworkGetEntityFromNetworkId(int netId) => Get<int>("NetworkGetEntityFromNetworkId", netId);
        public static bool NetworkDoesNetworkIdExist(int netId) => Get<bool>("NetworkDoesNetworkIdExist", netId);
        public static bool NetworkDoesEntityExistWithNetworkId(int netId) => Get<bool>("NetworkDoesEntityExistWithNetworkId", netId);
        public static bool NetworkGetEntityIsNetworked(int entity) => Get<bool>("NetworkGetEntityIsNetworked", entity);
        public static int NetworkGetEntityOwner(int entity) => Get<int>("NetworkGetEntityOwner", entity);
        public static bool NetworkHasControlOfEntity(int entity) => Get<bool>("NetworkHasControlOfEntity", entity);
        public static bool NetworkHasControlOfNetworkId(int netId) => Get<bool>("NetworkHasControlOfNetworkId", netId);
        public static bool NetworkRequestControlOfEntity(int entity) => Get<bool>("NetworkRequestControlOfEntity", entity);
        public static bool NetworkRequestControlOfNetworkId(int netId) => Get<bool>("NetworkRequestControlOfNetworkId", netId);
        public static int VehToNet(int vehicle) => Get<int>("VehToNet", vehicle);
        public static int PedToNet(int ped) => Get<int>("PedToNet", ped);
        public static int ObjToNet(int obj) => Get<int>("ObjToNet", obj);
        public static int NetToVeh(int netId) => Get<int>("NetToVeh", netId);
        public static int NetToPed(int netId) => Get<int>("NetToPed", netId);
        public static int NetToObj(int netId) => Get<int>("NetToObj", netId);
        public static int NetToEnt(int netId) => Get<int>("NetToEnt", netId);
        public static object GetGamePool(string poolName) => Get<object>("GetGamePool", poolName);
        public static int FindFirstPed(ref int outEntity) => FindFirst("FindFirstPed", ref outEntity);
        public static bool FindNextPed(int findHandle, ref int outEntity) => FindNext("FindNextPed", findHandle, ref outEntity);
        public static void EndFindPed(int findHandle) => Run("EndFindPed", findHandle);
        public static int FindFirstVehicle(ref int outEntity) => FindFirst("FindFirstVehicle", ref outEntity);
        public static bool FindNextVehicle(int findHandle, ref int outEntity) => FindNext("FindNextVehicle", findHandle, ref outEntity);
        public static void EndFindVehicle(int findHandle) => Run("EndFindVehicle", findHandle);
        public static int FindFirstObject(ref int outEntity) => FindFirst("FindFirstObject", ref outEntity);
        public static bool FindNextObject(int findHandle, ref int outEntity) => FindNext("FindNextObject", findHandle, ref outEntity);
        public static void EndFindObject(int findHandle) => Run("EndFindObject", findHandle);
        public static int FindFirstPickup(ref int outEntity) => FindFirst("FindFirstPickup", ref outEntity);
        public static bool FindNextPickup(int findHandle, ref int outEntity) => FindNext("FindNextPickup", findHandle, ref outEntity);
        public static void EndFindPickup(int findHandle) => Run("EndFindPickup", findHandle);

        private static int FindFirst(string name, ref int outEntity)
        {
            List<object> r = Resource.Current.Call(name);
            outEntity = r.Count > 1 ? (int)Conv.To(r[1], typeof(int)) : 0;
            return r.Count > 0 ? (int)Conv.To(r[0], typeof(int)) : 0;
        }

        private static bool FindNext(string name, int findHandle, ref int outEntity)
        {
            List<object> r = Resource.Current.Call(name, findHandle);
            outEntity = r.Count > 1 ? (int)Conv.To(r[1], typeof(int)) : 0;
            return r.Count > 0 && (bool)Conv.To(r[0], typeof(bool));
        }

        public static void SendNuiMessage(string jsonString) => Run("SendNuiMessage", jsonString);
        public static void SetNuiFocus(bool hasFocus, bool hasCursor) => Run("SetNuiFocus", hasFocus, hasCursor);
        public static void SetNuiFocusKeepInput(bool keepInput) => Run("SetNuiFocusKeepInput", keepInput);
        public static bool IsNuiFocused() => Get<bool>("IsNuiFocused");
        public static bool IsNuiFocusKeepingInput() => Get<bool>("IsNuiFocusKeepingInput");
        public static void RegisterNuiCallbackType(string callbackType) => Run("RegisterNuiCallbackType", callbackType);
        public static void RegisterNuiCallback(string callbackType, InputArgument callback) => Run("RegisterNuiCallback", callbackType, callback);
        public static void SetCursorLocation(float x, float y) => Run("SetCursorLocation", x, y);

        public static bool MumbleIsConnected() => Get<bool>("MumbleIsConnected");
        public static bool MumbleIsActive() => Get<bool>("MumbleIsActive");
        public static void MumbleSetActive(bool state) => Run("MumbleSetActive", state);
        public static bool MumbleIsPlayerTalking(int player) => Get<bool>("MumbleIsPlayerTalking", player);
        public static void MumbleSetVoiceChannel(int channel) => Run("MumbleSetVoiceChannel", channel);
        public static void MumbleClearVoiceChannel() => Run("MumbleClearVoiceChannel");
        public static void MumbleSetVoiceTarget(int targetId) => Run("MumbleSetVoiceTarget", targetId);
        public static void MumbleClearVoiceTarget(int targetId) => Run("MumbleClearVoiceTarget", targetId);
        public static void MumbleAddVoiceTargetChannel(int targetId, int channel) => Run("MumbleAddVoiceTargetChannel", targetId, channel);
        public static void MumbleAddVoiceTargetPlayerByServerId(int targetId, int serverId) => Run("MumbleAddVoiceTargetPlayerByServerId", targetId, serverId);
        public static void MumbleRemoveVoiceTargetPlayer(int targetId, int player) => Run("MumbleRemoveVoiceTargetPlayer", targetId, player);
        public static void MumbleSetTalkerProximity(float value) => Run("MumbleSetTalkerProximity", value);
        public static float MumbleGetTalkerProximity() => Get<float>("MumbleGetTalkerProximity");
        public static void MumbleSetVolumeOverrideByServerId(int serverId, float volume) => Run("MumbleSetVolumeOverrideByServerId", serverId, volume);
    }
}
