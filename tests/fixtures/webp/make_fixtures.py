"""Regenerates the real-encoder WebP fixtures test_upload_guard.cpp reads.

Run from anywhere with:  python3 -I tests/fixtures/webp/make_fixtures.py

Every picture is a few solid colours, nothing photographic. The metadata is
fake: a made-up camera, a made-up serial number, and GPS coordinates for a
point in Lake Michigan. These are here so strip_webp is tested against what
a real encoder (libwebp, through Pillow) writes, not only against our own
reading of the RIFF layout in tests/webp_fixtures.hpp.

The outputs are committed; rerunning this is only needed to change them.
"""

import pathlib

from PIL import Image, ImageCms, ImageDraw

HERE = pathlib.Path(__file__).resolve().parent

XMP = (
    b'<?xpacket begin="" id="W5M0MpCehiHzreSzNTczkc9d"?>'
    b'<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF '
    b'xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">'
    b'<rdf:Description xmlns:tiff="http://ns.adobe.com/tiff/1.0/" '
    b'tiff:Make="FixtureCam" tiff:Model="FixtureCam XMP Model"/>'
    b"</rdf:RDF></x:xmpmeta><?xpacket end=\"w\"?>"
)


def exif_block():
    exif = Image.Exif()
    exif[0x010F] = "FixtureCam"            # Make
    exif[0x0110] = "FixtureCam EXIF Model"  # Model
    exif[0xA431] = "FIXTURE-SERIAL-0001"    # BodySerialNumber
    gps = exif.get_ifd(0x8825)
    gps[1] = "N"
    gps[2] = (42.0, 0.0, 0.0)
    gps[3] = "W"
    gps[4] = (87.0, 0.0, 0.0)
    return exif.tobytes()


def picture(colours):
    image = Image.new("RGBA", (16, 16), colours[0])
    draw = ImageDraw.Draw(image)
    draw.rectangle((0, 8, 15, 15), fill=colours[1])
    draw.rectangle((8, 0, 15, 7), fill=colours[2])
    return image


def icc_profile():
    return ImageCms.ImageCmsProfile(ImageCms.createProfile("sRGB")).tobytes()


def main():
    common = {"exif": exif_block(), "xmp": XMP, "icc_profile": icc_profile()}

    picture([(200, 30, 30, 255), (30, 200, 30, 255), (30, 30, 200, 128)]).save(
        HERE / "lossy.webp", "WEBP", quality=80, **common
    )
    picture([(250, 250, 0, 255), (0, 250, 250, 255), (250, 0, 250, 255)]).save(
        HERE / "lossless.webp", "WEBP", lossless=True, **common
    )
    frames = [
        picture([(255, 0, 0, 255), (0, 0, 0, 255), (255, 255, 255, 255)]),
        picture([(0, 255, 0, 255), (0, 0, 0, 255), (255, 255, 255, 255)]),
        picture([(0, 0, 255, 255), (0, 0, 0, 255), (255, 255, 255, 255)]),
    ]
    frames[0].save(
        HERE / "animated.webp",
        "WEBP",
        save_all=True,
        append_images=frames[1:],
        duration=100,
        loop=0,
        lossless=True,
        **common,
    )


if __name__ == "__main__":
    main()
