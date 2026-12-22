fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vicem-garage'
description 'ViceM Apple Frosted-Glass NUI Garage with GTA VI vehicle spawning & parking'
author 'ViceM'
version '1.0.0'

shared_script 'config.lua'
server_script 'server.lua'
client_script 'client.lua'

ui_page 'html/index.html'

files {
    'html/index.html',
}

server_exports {
    'AddOwnedVehicle',
}
