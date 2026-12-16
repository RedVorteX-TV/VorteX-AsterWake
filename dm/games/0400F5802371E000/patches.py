# Experimental Android graphics budget, specific to the NUP main build.
# Keep the combined pool size unchanged at 2688 MiB. The observed texture
# pool filled at 512 MiB before the 128x128 HDR target could be allocated.
CUTS = {'ae47a0f46afa8322153bc8541855a908': [
    (0x2a69608, '0f00b152', '0f00a752', 'Graphics pool 1 default: 2176 to 896 MiB'),
    (0x2a6966c, '0c00a452', '0c00ae52', 'Graphics pool 3 default: 512 to 1792 MiB'),
]}
BINDING = [dict(what='Graphics pool defaults', now='build', goal='unreviewed',
                purpose='Texture allocation for New Game',
                why='Measured pool sizes and this build-specific initializer.')]

