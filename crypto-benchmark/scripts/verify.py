"""Independent BIP340 equation verification with python-ecdsa point arithmetic.

No private-key material is sent to this verifier. This is test tooling, not a
production cryptographic implementation.
"""
from functools import lru_cache
from hashlib import sha256
from ecdsa import SECP256k1, ellipticcurve

G=SECP256k1.generator
N=SECP256k1.order
P=SECP256k1.curve.p()

def tagged(tag, data):
    h=sha256(tag.encode()).digest()
    return sha256(h+h+data).digest()

@lru_cache(maxsize=16)
def point(pub):
    x=int.from_bytes(pub,'big')
    if len(pub)!=32 or x>=P:raise ValueError('Invalid public key')
    y=pow((pow(x,3,P)+7)%P,(P+1)//4,P)
    if pow(y,2,P)!=(pow(x,3,P)+7)%P:raise ValueError('Not on curve')
    if y&1:y=P-y
    return ellipticcurve.PointJacobi.from_affine(ellipticcurve.Point(SECP256k1.curve,x,y,N))

def verify(pubhex, msghex, sighex):
    try:
        pub,msg,sig=map(bytes.fromhex,(pubhex,msghex,sighex))
        if len(msg)!=32 or len(sig)!=64:return False
        r,s=int.from_bytes(sig[:32],'big'),int.from_bytes(sig[32:],'big')
        if r>=P or s>=N:return False
        e=int.from_bytes(tagged('BIP0340/challenge',sig[:32]+pub+msg),'big')%N
        R=G*s+point(pub)*((N-e)%N)
        return R!=ellipticcurve.INFINITY and not R.y()&1 and R.x()==r
    except (ValueError,AssertionError):return False

def selftest():
    # Fixture from the pinned uBitcoin tests/test_schnorr.cpp.
    pub='6930f46dd0b16d866d59d1054aa63298b357499cd1862ef16f3f55f1cafceb82'
    msg=tagged('some tag',b'Hello world!').hex()
    sig='49ece67cead2bd0ec6b926f376e0e17ebb27e744beadbdf4aeed67115470ae2e9ceb0c17f710c3c3c33480b55d8069b81a2894d09d3d759e3bea46f92cd1bd7f'
    assert verify(pub,msg,sig)
    assert not verify(pub,'00'*32,sig)
    assert not verify(pub,msg,sig[:-2]+'00')
    assert not verify(pub,msg,'ff'*64)
    assert not verify('ff'*32,msg,sig)

if __name__=='__main__':
    selftest();print('Independent signature verifier: valid and negative fixtures pass.')
