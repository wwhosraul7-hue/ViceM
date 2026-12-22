RegisterNetEvent('csclient:hello', function(text)
	print(('csclient: %s says "%s"'):format(GetPlayerName(source), text))
	TriggerClientEvent('csclient:back', source, 'hi from the server', { n = 3, list = { 1, 2 } })
end)
