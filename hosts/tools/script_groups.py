"""Which root scripts do the same work here and in ballance-tas: one row per kind of script, with the reason.
`same` is the main number of docs/impl/script-goal.md. A script no row names is `not classified` and in no sum but the
whole phase. What the other side does comes from the notes of the plan; its source has no licence and is not copied."""
import re

TABLE = [   # group, the whole name of the script, reason; "here" = with --unwatched none
    ('same', r'Gameplay_Ingame', 'steering, camera and force, every frame on both sides'),
    ('same', r'Gameplay_Events', 'waits for keys, every frame on both sides'),
    ('same', r'Gameplay_SectorManager', 'switches the sectors; the same few executions'),
    ('same', r'Event_handler', 'messages of the level; the other side runs it only when one comes, with the same result'),
    ('same', r'PE_Balloon Script', 'the end of the level; the other side polls it less often'),
    ('same', r'P[SC]_(Four|Two)Flames_MF Script', 'start and checkpoint: the distance to the ball; the other side polls it less often'),
    ('same', r'P_Modul_?\d\d(_MF S| s)cript', 'the machines: the distance to the ball, bodies on and off; polled less often over there'),
    ('same', r'AnimTrafo_MF Script', 'the ball changer'),

    ('same, since step 1', r'Gameplay_Energy', 'points and lives; the number is no longer drawn here, one block that moves a sprite stays'),
    ('same, since step 1', r'P_Extra_Life_MF Script', 'the distance to the ball; the texture coordinates are no longer moved here'),

    ('orbit of the points', r'P_Extra_Point_MF Script', 'here the six small balls are also moved, and TT Extra follows the x87'),

    ('ball pieces', r'Ball_(ResetPieces|Explosion)_\w+', 'the resets are not timed over there'),
    ('ball pieces', r'Ball_Stone Script', 'one execution here, none over there'),
    ('menu, tutorial', r'Menu_\w+|MenuLevel_Init|Loading_Screen|Gameplay_Tutorial', 'pictures and texts, or a few executions'),
    ('display, sound', r'Sound_Manager|Music_Manager', 'not run over there'),
    ('display, sound', r'Gameplay_(Sky|Blitz)|Ball_(Shadow|LightningSphere|PaperWind)|BallParticle_Frame script', 'not run over there, or only while something changes'),
    ('display, sound', r'P_Extra_Life Anim Script|P_Extra_Life_Particle_\w+ Script|P_Extra_Point_(Ball_Hit)?Frame\d+ script', 'the same'),
    ('display, sound', r'P_Modul_18_Particle Script|PC_TwoFlames_(Center|Small)Flame\w* script|PS_FourFlames_Flame_\w +script', 'the same'),
    ('load', r'Levelinit_build|Loading_Manager|Delete_LoadID|Gameplay_Refresh|\w+_Init', 'hulls and files are taken off, the other side reads both from tables outside its scripts'),
]


def group(script):
    return next((g for g, name, _ in TABLE if re.fullmatch(name, script)), 'not classified')
