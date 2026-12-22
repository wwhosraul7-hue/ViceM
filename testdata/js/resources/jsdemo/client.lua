exports('luaDouble', function(n) return n * 2 end)

AddEventHandler('jsdemo:fromJs', function(a, b)
	print(('lua got from js: %s %s'):format(a, b))
	TriggerEvent('jsdemo:fromLua', 'ok')
end)

CreateThread(function()
	Wait(1500)
	print(('lua calls the js export: %s'):format(exports.jsdemo:jsTriple(5)))
end)
