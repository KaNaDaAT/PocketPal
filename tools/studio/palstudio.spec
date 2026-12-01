# PyInstaller spec for PalStudio.exe, one file with no console. Built by build-exe.ps1.
from pathlib import Path

from PyInstaller.utils.hooks import collect_data_files, collect_submodules

here = Path(SPECPATH)
repo = here.parents[1]

datas = [
    (str(here / "studio" / "templates"), "studio/templates"),
    (str(here / "studio" / "static"), "studio/static"),
    (str(here / "schema" / "pack.schema.json"), "schema"),
    (str(repo / "firmware" / "partitions.csv"), "."),
]
datas += collect_data_files("esptool")
datas += collect_data_files("webview")

a = Analysis(
    [str(here / "launch.py")],
    pathex=[str(here)],
    datas=datas,
    hiddenimports=collect_submodules("esptool") + ["webview.platforms.winforms", "webview.platforms.edgechromium"],
    excludes=["tkinter", "matplotlib", "IPython", "pytest"],
)
pyz = PYZ(a.pure)
exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    name="PalStudio",
    icon=str(here / "build" / "palstudio.ico"),
    console=False,
    upx=False,
)
