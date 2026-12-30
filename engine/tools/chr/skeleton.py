"""Skeleton of the stand-in: joint positions in the bind pose (a relaxed A-pose). Model space: +y up, +z forward,
+x = the character's left. Every bone's bind rotation is the identity, so skinning matrix = R, joint - R * bind_joint."""
import numpy as np

S_L = np.array([0.174, 1.432, -0.015])                       # left shoulder
ARM1 = np.array([0.4695, -0.8829, 0.0])                      # upper arm direction, 28 degrees from vertical
E_L = S_L + 0.290 * ARM1
ARM2 = np.array([0.395, -0.905, 0.120]); ARM2 /= np.linalg.norm(ARM2)
W_L = E_L + 0.258 * ARM2
HAND = np.array([0.30, -0.94, 0.15]); HAND /= np.linalg.norm(HAND)

_j = [  # name, parent, position
    ('pelvis', None, (0, 0.955, 0.0)),
    ('spine1', 'pelvis', (0, 1.070, -0.005)),
    ('spine2', 'spine1', (0, 1.225, -0.015)),
    ('neck', 'spine2', (0, 1.490, -0.025)),
    ('head', 'neck', (0, 1.590, -0.002)),
    ('clavL', 'spine2', (0.030, 1.440, 0.0)),
    ('uarmL', 'clavL', S_L), ('farmL', 'uarmL', E_L), ('handL', 'farmL', W_L), ('fingL', 'handL', W_L + 0.088 * HAND),
    ('clavR', 'spine2', None), ('uarmR', 'clavR', None), ('farmR', 'uarmR', None), ('handR', 'farmR', None), ('fingR', 'handR', None),
    ('thighL', 'pelvis', (0.092, 0.930, 0.0)), ('shinL', 'thighL', (0.100, 0.510, 0.012)),
    ('footL', 'shinL', (0.104, 0.095, -0.020)), ('toeL', 'footL', (0.110, 0.028, 0.115)),
    ('thighR', 'pelvis', None), ('shinR', 'thighR', None), ('footR', 'shinR', None), ('toeR', 'footR', None),
]
NAMES = [j[0] for j in _j]
B = {n: i for i, n in enumerate(NAMES)}
PARENT = np.array([-1 if j[1] is None else B[j[1]] for j in _j])
J = np.zeros((len(_j), 3))
for i, (n, p, pos) in enumerate(_j):
    J[i] = np.array(pos) if pos is not None else J[B[n[:-1] + 'L']] * [-1, 1, 1]
NB = len(_j)
# Half joints: matrices turned by half of the joint's bend, for knees and elbows that keep their volume. (parent, child)
HALF = [('kneeL', 'thighL', 'shinL'), ('kneeR', 'thighR', 'shinR'), ('elbowL', 'uarmL', 'farmL'), ('elbowR', 'uarmR', 'farmR')]
for i, h in enumerate(HALF): B[h[0]] = NB + i
# The tunic below the belt. hem: hangs from the pelvis, except while rolling. apron: the front between the legs, lies over the thigh that is raised.
B['hem'], B['apron'] = NB + len(HALF), NB + len(HALF) + 1
NMATS = NB + len(HALF) + 2
