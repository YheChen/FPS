"""Depot, a two-bay warehouse for the Zombies economy tutorial."""

from kit_plan import Plan, INK, LINE, TEXT, MUTED, YARD, ROOM, FLAG, SITE, POINT, GLASS, COVER


def build(arena, plan_path):
    # The north four metres are sealed off from players. The two loading
    # hatches let bullets and climbing zombies through, but stop players.
    arena.border(6, 4)
    plan = Plan(1060, 680)
    plan.text(40, 44, "DEPOT", scale=4)
    plan.text(696, 44, "ZOMBIES   4 M GRID", MUTED)
    plan.text(806, 120, "NORTH", TEXT)
    plan.text(806, 148, "LOADING DOCK", MUTED)

    def at(x, z):
        return 400 + round(x * 30), 340 + round(z * 30)

    for x in range(-10, 12, 4):
        for z in range(-6, 8, 4):
            arena.place("floor", (x, -.2, z), (2, 2, 2))
            arena.decor("roof-flat-center", (x, 4, z), (2, 2, 2))
            arena.place("ceiling_concrete", (x, 4, z), (2, 1, 2), role="col_")
            plan.box(*at(x, z), 119, 119, LINE if z < -4 else YARD if x < 0 else ROOM)
            for side in (0, 1):
                arena.decor("wall-low", (x - 1.98 * side, 0, z - 1.98 * (1 - side)),
                            (.36, .003, 2), 1 - side)

    for z in (-6, -2, 6):
        arena.facade(0, 0, z, 1, "#")
        plan.box(*at(0, z), 6, 120, TEXT)
    arena.barrier(0, (0, 2, 2), (.32, 4, 4), 500)
    plan.box(*at(0, 2), 12, 120, SITE)

    # North wall, with separate clips in the 1.8 x 1.6 m openings.
    for x in (-10, -2, 2, 10):
        arena.facade(x, 0, -4, 0, "#")
    plan.box(*at(0, -4), 720, 6, TEXT)
    for area, sign in enumerate((-1, 1)):
        x = 6 * sign
        for direction in (-1, 1):
            arena.place("box_frame", (x + direction * 1.45, 2, -4), (1.1, 4, .24))
            # Deep jambs screen both risers even from the opposite side of
            # the opening. Their shadow is outside the direct approach lane.
            arena.place("box_frame", (x + direction * 1.01, 2, -3.64), (.22, 4, .48))
            arena.decor("column-thin", (x + direction * 1.01, 0, -3.4), (.95, 1.65, .95))
        arena.place("box_frame", (x, .4, -4), (1.8, .8, .24))
        arena.place("box_frame", (x, 3.2, -4), (1.8, 1.6, .24))
        arena.place("box_concrete", (x, 1.6, -3.76), (1.8, 1.6, .72), role="clip_")
        arena.window(area, (x, 0, -3.85), 180, area)
        plan.box(*at(x, -4), 54, 14, GLASS)
        for lane, dx in enumerate((-1, 1)):
            # Start out of sight behind the solid wall on either side.
            start = x + 4.6 * dx
            arena.zombie_spawn(area * 2 + lane, (start, .1, -5.35), area, area)
            plan.box(*at(start, -5.35), 16, 16, FLAG)

        arena.service_unit(x, 0, 2)
        plan.box(*at(x, 2), 60, 60, COVER)
        for z in (-1, 5):
            arena.lamp(x, 3.55, z)
            for dx in (-3.8, 3.8):
                arena.lamp_strip(x + dx, 3, z, 11)
        # Paired lane stripes lead to the door in the partition.
        for dz in (-1.48, 1.48):
            for offset in (1, 3):
                arena.decor("column-thin", (offset * sign, -.012, 2 + dz), (8, .012, .4))

    for i, (x, weapon, price) in enumerate(((-2, "smg", 400), (-10, "shotgun", 500),
                                            (6, "lmg", 1200))):
        # The LMG is on the south wall of the second bay.
        north = x < 0
        z = -3.76 if north else 7.76
        arena.decor("box_mount", (x, 1.54, z + (-.05 if north else .05)), (2.2, 1.24, .04))
        arena.wallgun(i, weapon, (x, 1.54, z), 180 if north else 0, price, price // 2)
        plan.box(*at(x, z), 50, 18, POINT)
        plan.text(*at(x - .1 * len(weapon), z), weapon, INK, 1)

    starts = [(-2.85, -2), (-1.15, -2), (-9.15, -2), (-10.85, -2),
              (-6, -2), (-2, 2), (-10, 2), (-6, 6)]
    markers = {f"spawn_{i}": (x, .1, z) for i, (x, z) in enumerate(starts)}
    markers["kill_height"] = (0, -6, 0)
    for i, (x, z) in enumerate(starts):
        plan.marker(*at(x, z), f"spawn_{i}")
    for i, (ink, label) in enumerate(((TEXT, "PLAYER START"), (FLAG, "HORDE START"),
                                      (GLASS, "BOARDS"), (POINT, "WALL WEAPON"),
                                      (SITE, "GATE 500"), (COVER, "SERVICE UNIT"))):
        y = 250 + i * 54
        plan.box(814, y, 16, 16, ink)
        plan.text(840, y, label)
    plan.text(174, 632, "DISPATCH")
    plan.text(537, 632, "STORAGE")
    plan.save(plan_path)
    return markers, {}


LAYOUT = {
    "build": build,
    "lighting": {"sun_direction": [.3, -1, .2], "sun_intensity": .6,
                 "ambient": [.31, .37, .43], "fog_density": .018,
                 "horizon_color": [.25, .4, .52]},
    "finishes": {"frame": ("metal", (.13, .25, .29)), "mount": ("metal", (.04, .08, .12))},
    "tints": {"wall": (.54, .67, .76), "column-thin": (1, .69, .13)},
}
