using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using CitizenFX.Core;
using CitizenFX.Core.Native;
using static CitizenFX.Core.Native.API;

public class ClientDemo : BaseScript
{
    private int ticks;

    public ClientDemo()
    {
        Debug.WriteLine($"cs started in {GetCurrentResourceName()}");

        EventHandlers["csclient:fromLua"] += new Action<string>(what => Debug.WriteLine($"cs got from lua: {what}"));
        TriggerEvent("csclient:fromCs", "one", 2);

        Exports.Add("csTriple", new Func<int, int>(n => n * 3));
        Debug.WriteLine($"cs calls the lua export: {Exports["csclient"].luaDouble(21)}");

        EventHandlers["csclient:back"] += new Action<string, dynamic>((text, data) =>
            Debug.WriteLine($"cs got from the server: {text} n={data.n} list={data.list.Count}"));
        TriggerServerEvent("csclient:hello", "coucou from cs");

        int ped = PlayerPedId();
        Vector3 at = GetEntityCoords(ped, false);
        Debug.WriteLine($"natives: ped {ped} at {Math.Round(at.X)}, {Math.Round(at.Y)}, {Math.Round(at.Z)}");
        Debug.WriteLine($"Game.PlayerPed {Game.PlayerPed.Handle}, by hash {Function.Call<int>(Hash.PLAYER_PED_ID)}");
        Debug.WriteLine($"my server id {GetPlayerServerId(PlayerId())}, players {Players.Count()}");

        int found = 0, find = FindFirstPed(ref found);
        bool more = FindNextPed(find, ref found);
        EndFindPed(find);
        Debug.WriteLine($"network: {Game.PlayerPed.NetworkId == GetPlayerServerId(PlayerId())} {NetToPed(PedToNet(ped)) == ped} {NetworkHasControlOfEntity(ped)} " +
            $"{Game.PlayerPed.Owner.ServerId == GetPlayerServerId(PlayerId())} {((List<object>)GetGamePool("CPed")).Count} {more} {Entity.FromNetworkId(60000) == null}");

        LocalPlayer.State.Set("mood", "happy", false);
        Debug.WriteLine($"state bag: {LocalPlayer.State["mood"]}");

        SetResourceKvp("cskey", "kept");
        Debug.WriteLine($"kvp: {GetResourceKvpString("cskey")}");

        RegisterCommand("csping", new Action<int, List<object>, string>((src, args, raw) =>
            Debug.WriteLine($"command csping {string.Join(" ", args)}")), false);
        ExecuteCommand("csping a b");

        EventHandlers["onClientScriptError"] += new Action<dynamic>(e =>
        {
            Debug.WriteLine($"cs heard an error: {e.resource} {e.runtime} {e.message} line {e.line}");
            if (((string)e.message).Contains("hidden")) CancelEvent();
        });
        EventHandlers["csclient:broken"] += new Action<string>(text => throw new InvalidOperationException(text));
        TriggerEvent("csclient:broken", "shown");
        TriggerEvent("csclient:broken", "hidden");

        Tick += OnTick;
        _ = Later();
    }

    [Command("cscmd")]
    private void CsCommand(List<object> args) => Debug.WriteLine($"[Command] cscmd {string.Join(" ", args)}");

    [Command("csshot")]
    private void Capture()
    {
        uint id = TakeVimpScreenshot((data, error) =>
        {
            if (data == null && !string.IsNullOrEmpty(error)) Debug.WriteLine($"csshot failed: {error}");
            else if (data != null && data.StartsWith("data:image/jpeg;base64,") && error == null)
                Debug.WriteLine($"csshot received {data.Length} characters");
            else throw new InvalidOperationException("Invalid screenshot result");
        }, width: 640, quality: 0.8);
        Debug.WriteLine($"csshot request {id}");
    }

    [EventHandler("csclient:back")]
    private void Back(string text) => Debug.WriteLine($"[EventHandler] got {text}");

    private async Task OnTick()
    {
        if (++ticks == 30)
        {
            Tick -= OnTick;
            Debug.WriteLine($"Tick ran {ticks} times");
        }
        await Task.CompletedTask;
    }

    private async Task Later()
    {
        await Delay(300);
        Debug.WriteLine("async code goes on after a Delay");
        ExecuteCommand("cscmd x y");
        Vehicle v = await World.CreateVehicle("adder", Game.PlayerPed.Position, 90f);
        Debug.WriteLine($"World.CreateVehicle came back: {(v == null ? "no vehicle (no such model here, or no game)" : v.Handle.ToString())}");
    }
}
