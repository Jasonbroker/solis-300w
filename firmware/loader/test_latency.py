"""Boundary cases for the on-board performance report."""
from latency import checks, port_checks
import unittest


class Latency(unittest.TestCase):
    def setUp(self):
        self.pages = {50: [200,1,200,1,200,1,1,0,30000,0,1,50000,0,0,0,0x36334c4d],
                      13: [0]*12+[199,1,0,1], 14: [0]*12+[199,0,1,0]}

        for bus in range(3):
            self.pages[15+bus]=[0]*4+[200,199]+[0]*10

    def results(self):
        return [ok for _,ok,_ in checks(self.pages.get)]

    def test_boundaries(self):
        self.assertEqual(self.results(), [True]*11)
        self.pages[50][0] = 199
        self.pages[50][8] += 1
        self.pages[50][11] += 1
        self.assertEqual(self.results(), [False]+[True]*7+[False,True,False])

    def test_power_group(self):
        self.pages[15][4:6]=[3961,3930]
        self.assertEqual(self.results()[:3], [True,False,True])

    def test_short_window(self):
        old = {k:list(v) for k,v in self.pages.items()}
        self.pages[50][:2] = [10200,1]
        old[50][:2] = [10001,0]
        self.assertTrue(self.results()[0])
        self.assertEqual([ok for _,ok,_ in port_checks(self.pages.get,old.get)],
                         [False]+[None]*7)
        old[50][0] = 10201
        with self.assertRaises(ValueError):
            list(port_checks(self.pages.get,old.get))

    def test_missing_or_failed(self):
        self.pages[50][6] = 0
        self.assertIsNone(self.results()[-1])
        self.pages[50][6:8] = [1,1]
        self.assertFalse(self.results()[-1])
        self.pages[14][12:15] = [0,0,0]
        self.assertIsNone(self.results()[5])


if __name__ == '__main__':
    unittest.main()
