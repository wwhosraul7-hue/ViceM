console.log('js started in', GetCurrentResourceName(), 'natives are', typeof GetEntityCoords);

on('jsdemo:fromLua', (what) => console.log('js got from lua:', what));
emit('jsdemo:fromJs', 'one', 2);

exports('jsTriple', (n) => n * 3);
console.log('js calls the lua export:', exports.jsdemo.luaDouble(21));

onNet('jsdemo:back', (text, data) => console.log('js got from the server:', text, JSON.stringify(data)));
setTimeout(() => emitNet('jsdemo:hello', 'coucou from js'), 500);

const ped = PlayerPedId();
const coords = GetEntityCoords(ped, false);
console.log('natives: ped', ped, 'at', coords.map((c) => Math.round(c)).join(', '));
console.log('my server id', GetPlayerServerId(PlayerId()));
const [find, first] = FindFirstPed();
console.log('network:', PedToNet(ped) === GetPlayerServerId(PlayerId()), NetToPed(PedToNet(ped)) === ped, NetworkHasControlOfEntity(ped), GetGamePool('CPed').length, first === ped, FindNextPed(find));

let ticks = 0;
const tick = setTick(() => {
	if (++ticks === 30) {
		clearTick(tick);
		console.log('setTick ran', ticks, 'times');
	}
});

let beats = 0;
const beat = setInterval(() => {
	if (++beats === 3) {
		clearInterval(beat);
		console.log('setInterval ran', beats, 'times');
	}
}, 200);

(async () => {
	await new Promise((resolve) => setTimeout(resolve, 300));
	console.log('async code goes on after a wait');
})();

on('onClientScriptError', (e) => {
	console.log('js heard an error:', e.resource, e.runtime, e.message, `${e.file}:${e.line}`);
	if (e.message.includes('hidden')) CancelEvent();
});
setTimeout(() => {
	throw new Error('shown');
}, 600);
setTimeout(async () => {
	throw new Error('hidden');
}, 700);
setTimeout(() => {
	Promise.reject(new Error('dropped'));
}, 800);

LocalPlayer.state.set('mood', 'happy', false);
console.log('state bag:', LocalPlayer.state.mood);

RegisterCommand('jsping', (src, args) => console.log('command jsping', args.join(' ')), false);
ExecuteCommand('jsping a b');
