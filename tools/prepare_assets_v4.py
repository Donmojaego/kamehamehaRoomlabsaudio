"""Prépare les assets de l'interface 0.4.0 à partir du pack « Kamehameha_Assets_Interface_2 » (PNG 1320 × 1450).

Usage : python3 tools/prepare_assets_v4.py <dossier du pack> [<dossier de la marque RoomLabs/common/brand>]
- recadre chaque élément sur ses limites alpha (index.json du pack) ;
- réduit à environ 2× la taille d'affichage (net en Retina, léger à charger) ;
- enregistre en WebP avec transparence dans ui/assets/<skin>_v4_<nom>.webp ;
- découpe le corps des potards (partie qui tourne) en disque.
"""
import json, os, sys
from PIL import Image, ImageDraw

SRC = sys.argv[1]
BRAND = sys.argv[2] if len(sys.argv) > 2 else None
OUT = os.path.join(os.path.dirname(__file__), '..', 'ui', 'assets')
SKINS = {'Bleu': 'bleu', 'Rouge': 'rouge', 'Manga': 'manga'}
WIDTH = {  # largeur de sortie (px)
    'Mode_': 220, 'Navigation_': 200, 'Onglet_': 240, 'Oscillateur_': 120, 'PreEcoute_': 130, 'FX_': 110,
    'Bouton_Vierge_Large': 240, 'Bouton_Vierge_Court': 120,
    'Fond_Tiroir': 900, 'Cadre_Tiroir': 900, 'Fond_Barre_Onglets': 900, 'Cadre_Barre_Onglets': 900,
    'Fond_Graphe': 560, 'Cadre_Graphe': 560, 'Fond_Emplacement_FX': 400, 'Cadre_Emplacement_FX': 400,
    'Fond_Selecteur_Preset': 800, 'Cadre_Selecteur_Preset': 800,
}
# corps des potards : (rayon / largeur, centre vertical / hauteur, angle de l'aiguille dessinée)
BODY = {'bleu': (0.31, 0.5), 'rouge': (0.31, 0.5), 'manga': (0.28, 0.455)}

idx = json.load(open(os.path.join(SRC, 'index.json')))
bounds = {e['file']: e['bounds'] for e in idx['entries']}

def width_for(name):
    for k, w in WIDTH.items():
        if name.startswith(k): return w
    return None

def disc(im, rf, cyf, size):
    w, h = im.size; r = rf * w; cx = w / 2; cy = h * cyf
    big = 4
    m = Image.new('L', (w * big, h * big), 0)
    ImageDraw.Draw(m).ellipse(((cx - r) * big, (cy - r) * big, (cx + r) * big, (cy + r) * big), fill=255)
    m = m.resize((w, h), Image.LANCZOS)
    out = Image.new('RGBA', (w, h), (0, 0, 0, 0)); out.paste(im, (0, 0), m)
    return out.crop((int(cx - r), int(cy - r), int(cx + r), int(cy + r))).resize((size, size), Image.LANCZOS)

total = 0
for folder, skin in SKINS.items():
    for f in sorted(os.listdir(os.path.join(SRC, folder))):
        if not f.endswith('.png'): continue
        key = f'{folder}/{f}'; name = f[:-4]
        im = Image.open(os.path.join(SRC, folder, f)).convert('RGBA').crop(tuple(bounds[key]))
        if name.startswith('Potard_Avance'):
            if name != 'Potard_Avance_Forme': continue          # même visuel pour tous les potards avancés
            im = disc(im, 0.33, 0.52, 120); name = 'Potard_Avance'
        elif name.startswith('Potard_'):
            if name != 'Potard_Reverb': continue                # même visuel HD pour les 4 potards principaux
            rf, cy = BODY[skin]; im = disc(im, rf, cy, 150); name = 'Potard'
        else:
            w = width_for(name)
            if w is None: continue
            h = round(im.height * w / im.width); im = im.resize((w, h), Image.LANCZOS)
        p = os.path.join(OUT, f'{skin}_v4_{name}.webp'); im.save(p, 'WEBP', quality=88, method=6)
        total += os.path.getsize(p)

if BRAND:  # éprouvette simple (masque blanc), teintée par l'interface à la couleur du skin
    im = Image.open(os.path.join(BRAND, 'rl_eprouvette_mask.png')).convert('RGBA')
    im = im.resize((round(im.width * 96 / im.height), 96), Image.LANCZOS)
    p = os.path.join(OUT, 'rl_eprouvette.png'); im.save(p, optimize=True); total += os.path.getsize(p)
print(f'{total / 1024:.0f} Ko')
