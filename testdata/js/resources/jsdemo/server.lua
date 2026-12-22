RegisterNetEvent('jsdemo:hello', function(text)
	print(('jsdemo: %s says "%s"'):format(GetPlayerName(source), text))
	TriggerClientEvent('jsdemo:back', source, 'hi from the server', { n = 3, list = { 1, 2 } })
end)
