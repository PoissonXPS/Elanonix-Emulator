# closed-form step-transition law (fitted exactly to all 32x8 observed entries)
F = [(7,0,8),(7,0,8),(15,2,16),(15,2,16),(5,1,4),(15,10,8),(19,14,8),(3,2,1)]
def table():
    return [[min(31,(p*r+q)//D) for (p,q,D) in F] for r in range(32)]
