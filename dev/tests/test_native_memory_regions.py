import sys
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from native_memory_regions import summarize_regions, summarize_private_resident, private_resident_bytes
import os


class RegionAttributionTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'win32', 'Windows kernel counter')
    def test_private_residency_tracks_live_touched_pages_without_trimming(self):
        before = private_resident_bytes(os.getpid())
        if before is None:
            self.skipTest('Kernel does not expose PROCESS_MEMORY_COUNTERS_EX2')
        pixels = bytearray(8 * 1024 * 1024)
        for offset in range(0, len(pixels), 4096):
            pixels[offset] = 1
        during = private_resident_bytes(os.getpid())
        self.assertIsNotNone(during)
        self.assertGreater(during, before + 4 * 1024 * 1024)
        self.assertIsNone(private_resident_bytes(0))

    def test_reservations_and_shared_image_regions_are_not_private_commit(self):
        report=summarize_regions([(1,65536,0x2000,0x20000,1),
                                  (2,4096,0x1000,0x1000000,2),
                                  (3,8192,0x1000,0x40000,3)])
        self.assertEqual(report['committed_bytes'],{'image':4096,'mapped':8192})
        self.assertEqual(report['private_allocation_count'],0)

    def test_split_committed_regions_share_one_allocation_bucket(self):
        report=summarize_regions([(65536,32768,0x1000,0x20000,65536),
                                  (98304,32768,0x1000,0x20000,65536),
                                  (131072,4096,0x1000,0x20000,131072)])
        self.assertEqual(report['committed_bytes']['private'],69632)
        self.assertEqual(report['private_allocation_count'],2)
        self.assertEqual(report['private_allocation_counts'],{'64k_to_1m':1,'under_64k':1})

    def test_private_resident_pages_group_mapped_and_private_allocations(self):
        regions=[(0x10000,0x3000,0x1000,0x20000,0x10000),
                 (0x20000,0x2000,0x1000,0x40000,0x20000)]
        report=summarize_private_resident(regions,[(0x10000,False),(0x11000,True),
                                                   (0x12000,False),(0x20000,False)])
        self.assertEqual(report['bytes'],3*4096)
        self.assertEqual(report['by_kind'],{'private':2*4096,'mapped':4096})
        self.assertEqual(report['largest_allocations'][0]['allocation_base'],0x10000)


if __name__=='__main__':unittest.main()
