savedcmd_/home/lkp/project/intent_device.mod := printf '%s\n'   intent_device.o | awk '!x[$$0]++ { print("/home/lkp/project/"$$0) }' > /home/lkp/project/intent_device.mod
