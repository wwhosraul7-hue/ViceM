import unittest
from frame_geometry import content_insets as f
class Convert(unittest.TestCase):
 def test_retina(self):
    self.assertEqual(f(960,540,[1920,1080,8,32,8,8]),(16,4,4,4))
 def test_fullscreen(self):
    self.assertEqual(f(1920,1080,[1920,1080,0,0,0,0]),(0,0,0,0))
 def test_fractional(self):
    self.assertEqual(f(1536,864,[1920,1080,5,30,5,5]),(24,4,4,4))
 def test_invalid(self):
    for w,h,g in [(960,520,(1920,1080,0,0,0,0)),(800,450,(1920,1080,0,700,0,0)),(float('nan'),450,(1920,1080,0,0,0,0)),(800,450,None),(800,450,(800,450,0,-1,0,0)),(300,199,(300,199,0,0,0,0))]:
        self.assertIsNone(f(w,h,g))
if __name__=='__main__':unittest.main()
