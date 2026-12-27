"""Rectangle packing for lightmap charts."""
import numpy as np
PAGE = 128
class SkyPacker:
    """Skyline packer (bottom-left): fills the pages of one cluster much better than shelves do."""
    def __init__(self, base, pad=2): self.base = base; self.sky = []; self.pad = pad
    def place(self, w, h):
        PAD = self.pad
        W, Hh = w + 2 * PAD, h + 2 * PAD
        for pi, s in enumerate(self.sky):
            best = None
            for x in range(0, PAGE - W + 1):
                if x and s[x] == s[x - 1] and s[min(x + W - 1, PAGE - 1)] == s[min(x + W - 2, PAGE - 1)]: continue
                y = int(s[x:x + W].max())
                if y + Hh <= PAGE:
                    waste = y * W - int(s[x:x + W].sum()); key = (y + Hh, waste)
                    if best is None or key < best[0]: best = (key, x, y)
            if best:
                _, x, y = best; s[x:x + W] = y + Hh; return self.base + pi, x + PAD, y + PAD
        self.sky.append(np.zeros(PAGE, int)); return self.place(w, h)
