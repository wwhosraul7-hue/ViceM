exports('luaDouble', function(n) return n * 2 end)

AddEventHandler('csclient:fromCs', function(a, b)
	print(('lua got from cs: %s %s'):format(a, b))
	TriggerEvent('csclient:fromLua', 'ok')
end)

CreateThread(function()
	Wait(1500)
	print(('lua calls the cs export: %s'):format(exports.csclient:csTriple(5)))
end)
