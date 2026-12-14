"""Generate the one-line HDMI release label for both image and update builds."""
import re
from pathlib import Path

def release_label(version, product=None):
    """Use the product VERSION. Serial protocol versions are independent."""
    if product is None:
        product = (Path(__file__).resolve().parents[2]/'VERSION').read_text()
    product = product.strip()
    if not re.fullmatch(r'[0-9]+\.[0-9]+(?:\.[0-9]+)?', product) or len(product)>31:
        raise ValueError('Invalid AV_Banger product VERSION')
    base = 'V'+product
    suffix = re.sub(r'^(?:RELEASE-)?\d{8}-', '', version.upper())
    if suffix in ('FINAL', 'STABLE', base, base[1:]):
        return base
    label = base+' '+suffix
    if len(label)>32 or not re.fullmatch(r'[A-Z0-9][A-Z0-9._-]*', suffix):
        raise ValueError('Invalid or oversized HDMI release label: '+repr(label))
    return label
