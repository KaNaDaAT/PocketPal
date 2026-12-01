"""Renders docs/make-your-own.md as a PDF. Covers the Markdown that guide uses: headings,
paragraphs, numbered and bulleted lists nested by indent, images, code blocks, **bold**, `code`
and links. Needs reportlab (requirements-build.txt).
Run: python -m studio.guide_pdf docs/make-your-own.md OUT.pdf"""

from __future__ import annotations

import io
import re
import sys
from pathlib import Path

from PIL import Image
from reportlab.lib import colors
from reportlab.lib.enums import TA_CENTER
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.units import mm
from reportlab.platypus import (CondPageBreak, Flowable, Image as RLImage, Paragraph, Preformatted,
                                SimpleDocTemplate, Spacer, Table, TableStyle)

from .examples import board_view

GREEN = colors.HexColor("#2f7d5b")
INK = colors.HexColor("#1d1c1a")
MUTED = colors.HexColor("#6f6b64")
LINE = colors.HexColor("#d9d5ce")
CODE_BG = colors.HexColor("#f3f1ec")
MARGIN = 20 * mm
INDENT = 5.2  # points per space of Markdown indent
IMAGE_WIDTH = 112 * mm
FONT, BOLD, MONO = "Helvetica", "Helvetica-Bold", "Courier"

BODY = ParagraphStyle("body", fontName=FONT, fontSize=10.5, leading=15, textColor=INK, spaceAfter=5)
TITLE = ParagraphStyle("title", fontName=BOLD, fontSize=26, leading=31, textColor=INK, spaceAfter=6)
H2 = ParagraphStyle("h2", fontName=BOLD, fontSize=16, leading=20, textColor=GREEN, spaceBefore=16, spaceAfter=8)
CAPTION = ParagraphStyle("caption", parent=BODY, fontSize=8.5, leading=11, textColor=MUTED, alignment=TA_CENTER,
                         spaceBefore=3, spaceAfter=10)
CODE = ParagraphStyle("code", fontName=MONO, fontSize=8.8, leading=11.5, textColor=INK)


def inline(text: str) -> str:
    """Markdown inline markup to ReportLab's paragraph markup."""
    text = text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    parts = re.split(r"(`[^`]+`)", text)
    out = []
    for part in parts:
        if part.startswith("`") and part.endswith("`") and len(part) > 1:
            out.append(f'<font face="{MONO}" size="9.5" color="#1d1c1a" backColor="#eeebe4">{part[1:-1]}</font>')
            continue
        part = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", part)
        part = re.sub(r"\[([^\]]+)\]\((https?://[^)]+)\)", r'<link href="\2" color="#2f7d5b">\1</link>', part)
        part = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r"\1", part)  # links to other files: just the text
        out.append(part)
    return "".join(out)


class Rule(Flowable):
    def __init__(self, width: float, color=LINE, thickness: float = 0.8):
        super().__init__()
        self.width, self.color, self.thickness = width, color, thickness
        self.height = thickness

    def draw(self):
        self.canv.setStrokeColor(self.color)
        self.canv.setLineWidth(self.thickness)
        self.canv.line(0, 0, self.width, 0)


def cover_art() -> RLImage:
    """Sprout in its garden on the round screen, drawn from the example pictures."""
    buf = io.BytesIO()
    board_view().save(buf, "PNG")
    buf.seek(0)
    return RLImage(buf, width=62 * mm, height=62 * mm)


def image(path: Path, alt: str, width: float) -> list:
    """A framed screenshot with its caption. The first flowable carries `need`, the height of all."""
    with Image.open(path) as im:
        w, h = im.size
    pic = RLImage(str(path), width=width, height=width * h / w)
    framed = Table([[pic]], colWidths=[width + 2], style=TableStyle([
        ("BOX", (0, 0), (-1, -1), 0.6, LINE), ("LEFTPADDING", (0, 0), (-1, -1), 1),
        ("RIGHTPADDING", (0, 0), (-1, -1), 1), ("TOPPADDING", (0, 0), (-1, -1), 1),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 1)]))
    spacer = Spacer(1, 4)
    spacer.need = 4 + width * h / w + 4 + 30  # spacer, picture with frame, caption
    return [spacer, framed, Paragraph(inline(alt), CAPTION)]


def code_block(lines: list[str], indent: float, width: float) -> Table:
    pre = Preformatted("\n".join(lines), CODE)
    t = Table([[pre]], colWidths=[width - indent], style=TableStyle([
        ("BACKGROUND", (0, 0), (-1, -1), CODE_BG), ("BOX", (0, 0), (-1, -1), 0.5, LINE),
        ("LEFTPADDING", (0, 0), (-1, -1), 8), ("RIGHTPADDING", (0, 0), (-1, -1), 8),
        ("TOPPADDING", (0, 0), (-1, -1), 6), ("BOTTOMPADDING", (0, 0), (-1, -1), 6)]))
    t.hAlign = "LEFT"
    return Table([[t]], colWidths=[width], style=TableStyle([
        ("LEFTPADDING", (0, 0), (-1, -1), indent), ("RIGHTPADDING", (0, 0), (-1, -1), 0),
        ("TOPPADDING", (0, 0), (-1, -1), 2), ("BOTTOMPADDING", (0, 0), (-1, -1), 8)]))


def story(md: Path, width: float) -> list:
    """The flowables for the Markdown file `md`. Images resolve relative to it."""
    lines = md.read_text(encoding="utf-8").splitlines()
    out: list = []
    para: list[str] = []
    para_style: ParagraphStyle | None = None
    para_bullet: str | None = None
    i = 0

    def flush() -> None:
        nonlocal para, para_style, para_bullet
        if para:
            text = inline(" ".join(para))
            out.append(Paragraph(text, para_style, bulletText=para_bullet) if para_bullet
                       else Paragraph(text, para_style))
        para, para_style, para_bullet = [], None, None

    def style_at(indent: float, marker: str | None) -> ParagraphStyle:
        if marker is None:
            return ParagraphStyle(f"p{indent}", parent=BODY, leftIndent=indent * INDENT)
        return ParagraphStyle(f"l{indent}{marker}", parent=BODY, leftIndent=(indent + len(marker) + 1) * INDENT,
                              bulletIndent=indent * INDENT, bulletFontName=BOLD if marker[0].isdigit() else FONT,
                              bulletColor=GREEN if marker[0].isdigit() else INK)

    while i < len(lines):
        raw = lines[i]
        stripped = raw.strip()
        indent = len(raw) - len(raw.lstrip(" "))
        if not stripped:
            flush()
            i += 1
            continue
        if stripped.startswith("```"):
            flush()
            block = []
            i += 1
            while i < len(lines) and not lines[i].strip().startswith("```"):
                block.append(lines[i][indent:] if lines[i][:indent].strip() == "" else lines[i].strip())
                i += 1
            out.append(code_block(block, indent * INDENT, width))
            i += 1
            continue
        if stripped.startswith("# "):
            flush()
            out.append(Paragraph(inline(stripped[2:]), TITLE))
            i += 1
            continue
        if stripped.startswith("## "):
            flush()
            out.extend([CondPageBreak(60 * mm), Paragraph(inline(stripped[3:]), H2), Rule(width), Spacer(1, 6)])
            i += 1
            continue
        m = re.fullmatch(r"!\[([^\]]*)\]\(([^)]+)\)", stripped)
        if m:
            flush()
            out.extend(image(md.parent / m.group(2), m.group(1), min(width - indent * INDENT, IMAGE_WIDTH)))
            i += 1
            continue
        m = re.match(r"(\d+\.|-) (.*)", stripped)
        if m:
            flush()
            marker = m.group(1)
            para, para_style = [m.group(2)], style_at(indent, marker)
            para_bullet = marker if marker[0].isdigit() else "\u2022"
            i += 1
            continue
        if para:
            para.append(stripped)
        else:
            para, para_style = [stripped], style_at(indent, None)
        i += 1
    flush()
    return keep_with_images(out)


def keep_with_images(flow: list) -> list:
    """Starts a new page before the step a screenshot belongs to when the screenshot would not fit."""
    out: list = []
    for item in flow:
        need = getattr(item, "need", None)
        if need and out and isinstance(out[-1], Paragraph):
            out.insert(len(out) - 1, CondPageBreak(need + 40))
        elif need:
            out.append(CondPageBreak(need))
        out.append(item)
    return out


def build(md: Path, out: Path) -> Path:
    width = A4[0] - 2 * MARGIN
    title = md.read_text(encoding="utf-8").splitlines()[0].lstrip("# ").strip()

    def page(canv, doc):
        canv.saveState()
        canv.setFont(FONT, 8)
        canv.setFillColor(MUTED)
        canv.drawString(MARGIN, 12 * mm, f"PocketPal  -  {title}")
        canv.drawRightString(A4[0] - MARGIN, 12 * mm, str(doc.page))
        canv.restoreState()

    flow = story(md, width)
    cover = Table([[cover_art()]], colWidths=[width], style=TableStyle([("ALIGN", (0, 0), (-1, -1), "CENTER"),
                                                                       ("BOTTOMPADDING", (0, 0), (-1, -1), 10)]))
    flow = flow[:1] + [Paragraph("A step-by-step guide for Pal Studio and the PocketPal board", ParagraphStyle(
        "sub", parent=BODY, fontSize=12, textColor=MUTED, spaceAfter=14)), cover] + flow[1:]
    out.parent.mkdir(parents=True, exist_ok=True)
    doc = SimpleDocTemplate(str(out), pagesize=A4, leftMargin=MARGIN, rightMargin=MARGIN, topMargin=18 * mm,
                            bottomMargin=20 * mm, title=title, author="PocketPal", subject="Pal Studio guide")
    doc.build(flow, onFirstPage=page, onLaterPages=page)
    return out


def main() -> None:
    md = Path(sys.argv[1] if len(sys.argv) > 1 else "docs/make-your-own.md")
    out = Path(sys.argv[2] if len(sys.argv) > 2 else md.with_suffix(".pdf"))
    print(f"wrote {build(md, out)}")


if __name__ == "__main__":
    main()
