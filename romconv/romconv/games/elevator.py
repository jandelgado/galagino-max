# Taito SJ games without the 68705 MCU, MAME taito/taitosj.cpp `nomcu`:
#   elevator: Elevator Action, set elevatorb (bootleg, protection patched
#             out), files of romszip/elevator.zip
#   jungleh:  Jungle Hunt (US), clone of junglek, files of romszip/junglek.zip
#   alpine:   Alpine Ski (set 1), files of romszip/alpine.zip: main ROM 0000-7fff
#             only (no bank 1 ROM), gfx 16 KB (the rest of the region reads 0)
#   bioatack: Bio Attack, files of romszip/bioatack.zip: main ROM 0000-7fff only,
#             gfx 32 KB
#   spacecr:  Space Cruiser, files of romszip/spacecr.zip: bank 1 is 8 KB
#             (6000-7fff), gfx 24 KB
# Main ROM: 0000-7fff, then bank 1 7000-7fff (ic52, MAME region 0x11000;
# spacecr: 6000-7fff, region 0x10000).
# Gfx ROM: read by the CPU through d404 and copied into character RAM, so
# tiles are decoded at render time, not here.
# Draw order: MAME taitosj_state::compute_draw_order() on the layer PROM,
# 32 priority values (d300 & 0x1f) x 4 planes back to front
# (0 = sprites, 1..3 = tilemaps).
from functools import partial

from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.plan.budget import log_sizes


def _elevator_roms(ctx):
    def rom(names, sha1):
        return ctx.rom(names, sha1)

    main = (rom(["elevatorb/eabl_12.2732.ic69"], "fad660d2983daad478085be3b1a951b0864485dd") +
            rom(["elevatora/ea_13.2732.ic68"], "b72fea84f8322463ff224e3b06698a1ed7e305b7") +
            rom(["elevatora/ea_14.2732.ic67"], "11b68b89ab0f580bfe88047e59bd9bba237a2eb4") +
            rom(["elevatorb/eabl_15.2732.ic66"], "99f23d82d7866e4bca8f5a508e0913673d12489b") +
            rom(["elevatora/ea_16.2732.ic65"], "a7657d3d661421d1fca3b04e4025725272b77203") +
            rom(["elevatora/ea_17.2732.ic64"], "163daa07b6d45469f18e4f4a1904b60a890c8699") +
            rom(["elevatorb/eabl_18.2732.ic55"], "1de128cf96e6d976f6f09e4ac2b4d2507935bfe9") +
            rom(["elevatorb/eabl_19.2732.ic54"], "b2f684b61feb31e3d1856c16edcef33262f68581") +
            rom(["elevatorb/eabl.2732.ic52"], "e8980536f787fcb603943d4b2b3a64f475e51a16"))
    sound = (rom(["ba3__09.2732.ic70", "ea_9.2732.ic70"], "abb916d675ee85032697d656121d4f525202cab3") +
             rom(["ba3__10.2732.ic71", "ea_10.2732.ic71"], "9970fba3afeaaaa7fd217f0704fb9df9cf13cf65"))
    gfx = (rom(["elevatora/ea_20.2732.ic1"], "a8e3a0886ea5dc8e70aa280b4cef5fb26ca0e125") +
           rom(["elevatora/ea_21.2732.ic2"], "0ba292ac34dbf779a929db6358cd842d38077b3d") +
           rom(["elevatora/ea_22.2732.ic3"], "f1a18c09e31edb4ec3ad7ab853f425383ca22314") +
           rom(["elevatora/ea_23.2732.ic4"], "0767701213920d30d5a3a226b25cfbbd3f24437a") +
           rom(["elevatora/ea_24.2732.ic5"], "fe116c53a7e8ac523a17249a56df9f40b503b30d") +
           rom(["elevatora/ea_25.2732.ic6"], "646491c1d28904d9e662b1bff554bb74ec47708d") +
           rom(["elevatora/ea_26.2732.ic7"], "30bca7f5214bf424aa10184094947496f054ddf4") +
           rom(["elevatorb/eabl_27.2732.ic8"], "ec4db1392967f3959574bc4ca03e95938a6e5173"))
    prom = rom(["eb16.ic22"], "d233f1bf8a3e6cd876853ffd721b9b64c61c9047")
    return main, sound, gfx, prom


# MAME ROM_START( jungleh ): clone files under jungleh/, parent files at top
def _jungleh_roms(ctx):
    def kn(names_sha1):
        return b"".join(bytes(ctx.rom(["jungleh/" + n, n], h)) for n, h in names_sha1)

    main = kn([("kn41a", "d6de28766aab90b5dbca7f74612ec8eafd144348"),
               ("kn42.bin", "c3d2cf776598cb2d8684fa0b3ea7af90af9e8dae"),
               ("kn43.bin", "af961b671dc4c865d0181d08a70b902bb96f29d0"),
               ("kn44.bin", "57a1ddc07009f0dbd423cbe111b886e919a8bb0a"),
               ("kn45.bin", "7c387f0aeb9497b026d8838ee6ea7ff11dea506a"),
               ("kn46a", "bac17c9828002b644f15933149a205a008a561d3"),
               ("kn47.bin", "c57dec92998b971d76aecd23674c25cf7b8be667"),
               ("kn48a", "b3ddcc37860a2693d45a85970926662cbb96bd0e"),
               ("kn60.bin", "82f4cebeba90419e83a00427b671985824babd7a")])
    sound = kn([("kn57-1.bin", "84eadbc5c6a37c53c104e4ac1fd273b6b2a335e5"),
                ("kn58-1.bin", "867d9352cde4d6496f59e790cbbf15302a55364e"),
                ("kn59-1.bin", "1e0c52ec6b1d3cfd47247db71bcf3fe476c32039")])
    gfx = kn([("kn49a", "10c39abc49786154396c00bd35a51b826e5f6bd0"),
              ("kn50a", "b2d3ab8a53ef3ca55165a5bda9be0829f53be6c9"),
              ("kn51a", "de5f9b953f277986679ab958772571d8417a0ce2"),
              ("kn52a", "80569807ae36b4c5ad90e9e736ce9d0d0ea486ec"),
              ("kn53a", "d7ab6a240bb1ac80d3903cb694e55fd6d3670faa"),
              ("kn54a", "8c926db731073313daced31a168da6ac07a6d5cb"),
              ("kn55.bin", "df7454a1c3676181eca698bb3b2ef3253a45ca0f"),
              ("kn56a", "218cd75f77c858c3714a8f03aea2c7ee88a212dd")])
    prom = ctx.rom(["eb16.22"], "d233f1bf8a3e6cd876853ffd721b9b64c61c9047")
    return main, sound, gfx, prom


# MAME ROM_START( alpine ): set 1 files at the top of the zip
def _alpine_roms(ctx):
    def rh(names_sha1):
        return b"".join(bytes(ctx.rom([n], h)) for n, h in names_sha1)

    main = rh([("rh16.069", "d1904eac06f2ee0c491c2da04ec6191eb1ddca69"),
               ("rh17.068", "a4f9c2b61d0d73c30f7e3a440b9c879c19809303"),
               ("rh18.067", "37b97dd4a5d53df9a86593fd0a53c95475fa09d0"),
               ("rh19.066", "29fb6405ced78662c4d98deeac5593d7bc42d954"),
               ("rh20.065", "0849aa0aa64c87b7f5c10f8a78caae8219059cfa"),
               ("rh21.064", "728714ec24962da1c54fc35dc3688d555a4ad101"),
               ("rh22.055", "b9b275014572c4c67558516d0c3c36d01e84e9ef"),
               ("rh23.054", "a48bf7044afa7388f68e05fdb2e63c2b04945462")])
    sound = rh([("rh13.070", "1d5479f10cdcc437241bb17c22204fb3ee60f8cb")])
    gfx = rh([("rh24.001", "df68a1bae7f06dff9469f8ef3095a802af3cb354"),
              ("rh25.002", "0016e9fff506e3d1f6a9bd8ebb23b62af00902ca"),
              ("rh26.003", "e3dd30a1036ec81b3867dc1c0d20449422d50c31"),
              ("rh27.004", "1a3046a7d12ad8107750abfb8a801cf9cd372d0f")])
    prom = ctx.rom(["eb16.22"], "d233f1bf8a3e6cd876853ffd721b9b64c61c9047")
    return main, sound, gfx, prom


# MAME ROM_START( bioatack ): files at the top of the zip
def _bioatack_roms(ctx):
    def aa8(names_sha1):
        return b"".join(bytes(ctx.rom([n], h)) for n, h in names_sha1)

    main = aa8([("aa8-01.69", "bdec8160a99a1869bd004e8177ac075bd52ee3c9"),
                ("aa8-02.68", "403fa7133d7571b53c19f9175ee844349a43ae4e"),
                ("aa8-03.67", "6b0de7dbfcc2a56b6c3fce4b94687174002a7217"),
                ("aa8-04.66", "672de6978a187c2014401090c1d7fd79f7dd7c28"),
                ("aa8-05.65", "5536c37e9b6ac290fc8a86ab194d15f63a1d40b5"),
                ("aa8-06.64", "abc00554e27cfb9db5c60e7c9127e33d1f4d5a5f"),
                ("aa8-07.55", "ed974fdd4e1d69f08eb8214cb91493086f7ae6ed"),
                ("aa8-08.54", "27fc30e1c82ade6a7adda1891b78ca3e44643fd1")])
    sound = aa8([("aa8-17.70", "ae31aff6cb34ffa8ce8a3574697b89f6d9dd273c")])
    gfx = aa8([("aa8-09.1", "04de2d285f98275ca5809261d264504f9638d2b0"),
               ("aa8-10.2", "50f3aee729dfda34b1025541f1ee59394e4c386d"),
               ("aa8-11.3", "a6893a86c3f6e9e17eb31381eea36bd17edf1e62"),
               ("aa8-12.4", "9d343bc2294a74df6fc2234e250bf4cdd4970d7c"),
               ("aa8-13.5", "b7806e5a8f639795b43553689675861f043ec702"),
               ("aa8-14.6", "b47095fe48572b9354dd80a9dda9dc45842f0369"),
               ("aa8-15.7", "9ce15d3e5bfbab84913a6fa0830d438c63a86de7"),
               ("aa8-16.8", "f059ed8482a06c5495c6b3a6e55dbda6b77a894c")])
    prom = ctx.rom(["eb16.22"], "d233f1bf8a3e6cd876853ffd721b9b64c61c9047")
    return main, sound, gfx, prom


# MAME ROM_START( spacecr ): files at the top of the zip
def _spacecr_roms(ctx):
    def cg(names_sha1):
        return b"".join(bytes(ctx.rom([n], h)) for n, h in names_sha1)

    main = cg([("cg01.69", "868b109c16fb5ebee576b90392c6ebfec37d4139"),
               ("cg02.68", "f077c42e7ac865875355bcf76483fbab3d66eb38"),
               ("cg03.67", "4a5147473a11cb8da56de9e835dacb5b3ce9b084"),
               ("cg04.66", "646e2d819d2727395d13a38a3560e5a71db700fa"),
               ("cg05.65", "f79aa1a778190ee6e30d0b78643286cbf64dca45"),
               ("cg06.64", "e3f74fb480c265f75d0e49cd60d7cfc6e1e37eb4"),
               ("cg07.55", "49d6f3d875a83584514bea8a0f6cff175f5030f5"),
               ("cg08.54", "8dcbd394e241587401db4199ac58138b1142a07a"),
               ("cg09.53", "0bd2bedb7ce2176943fdb0cd640549f09b8807fa"),
               ("cg10.52", "e567754b2b55489ab63ebafc5ad0cc3853d9c8a1")])
    sound = cg([("cg17.70", "36d373a5bfc5cf4fda84eb8011177737ee04acdd"),
                ("cg18.71", "117a6ed2b5039bf072fb1ee59c5307ec9a2883b3"),
                ("cg19.72", "c0fb2dcfcc62e694ed11bd116b992859e10de55a")])
    gfx = cg([("cg11.1", "cac5a16a86c53e5e85a4ce323554bb0d6173622d"),
              ("cg12.2", "a004df9631dd13f083886cc76652166ee8c6da2c"),
              ("cg13.3", "6e87748733ee95c2ec360e7fb3c24059ddd72468"),
              ("cg14.4", "76e866cf160bcbc353dec1d30d636c3f2f1b0ffe"),
              ("cg15.5", "0f1bf28d9dfa50a3098820cfbd5271bc1cdc987b"),
              ("cg16.6", "9ff848758b5b41b59eb4a48191c37d018810017e")])
    prom = ctx.rom(["eb16.22"], "d233f1bf8a3e6cd876853ffd721b9b64c61c9047")
    return main, sound, gfx, prom


def _check_draw_order(order):
    # attract mode: back to front b m s f (tilemap 3, 2, sprites, tilemap 1)
    if order[4 * 0x06:4 * 0x06 + 4] != [3, 2, 0, 1]:
        raise ConversionError(f"layer PROM draw order differs from the attract mode order: {order[24:28]}")


def _draw_order(prom):
    order = []
    for i in range(32):
        mask, planes = 0, [0] * 4
        for j in range(3, -1, -1):
            data = prom[0x10 * (i & 0x0f) + mask] & 0x0f
            data = data >> 2 if i & 0x10 else data & 0x03
            mask |= 1 << data
            planes[j] = data
        order += planes
    return order


_CHARRAM = 0x3000   # Arena::alloc in the machine ctor


def _convert(game: str, ctx: Context) -> None:
    main, sound, gfx, prom = {"elevator": _elevator_roms, "jungleh": _jungleh_roms, "alpine": _alpine_roms,
                              "bioatack": _bioatack_roms, "spacecr": _spacecr_roms}[game](ctx)

    order = _draw_order(prom)
    _check_draw_order(order)

    for asset, data in (("main_rom", main), ("sound_rom", sound), ("gfx_rom", gfx), ("draw_order", order)):
        name = f"{game}_{asset}"
        with ctx.header(f"{name}.h") as f:
            emit_compressed(f, name, "unsigned char", "", len(data), list(data))
        ctx.log.info(f"wrote {name}.h")

    sizes = {"main": len(main), "sound": len(sound), "gfx": len(gfx), "order": len(order), "charram": _CHARRAM}
    log_sizes(ctx, sizes)


JOBS = (
    Job(name="elevator", convert=partial(_convert, "elevator"), machine="elevator", zips=("elevator.zip",)),
    Job(name="jungleh", convert=partial(_convert, "jungleh"), machine="jungleh", zips=("junglek.zip",)),
    Job(name="alpine", convert=partial(_convert, "alpine"), machine="alpine", zips=("alpine.zip",)),
    Job(name="bioatack", convert=partial(_convert, "bioatack"), machine="bioatack", zips=("bioatack.zip",)),
    Job(name="spacecr", convert=partial(_convert, "spacecr"), machine="spacecr", zips=("spacecr.zip",)),
)
