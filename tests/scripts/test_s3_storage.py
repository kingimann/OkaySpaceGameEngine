#!/usr/bin/env python3
"""scripts/s3_storage.py (the publish scripts' S3 copy) against AWS's published Signature Version 4 examples: the four Amazon S3
header-signing examples, the S3 presigned-URL example and three cases of AWS's SigV4 test suite. The expected values were typed in
from AWS's documentation; the keys are AWS's documented example keys, not real ones. Also the settings order and the object address.
Nothing here uses the network."""
import os
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import s3_storage as s3  # noqa: E402

S3_ID, S3_SECRET, T2013 = "AKIAIOSFODNN7EXAMPLE", "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY", 1369353600   # lint-allow: secret (AWS's documented example keys, not real ones)
SUITE_ID, SUITE_SECRET, T2015 = "AKIDEXAMPLE", "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY", 1440938160
EMPTY = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"


def sig(headers):
    return dict(headers)["Authorization"].split("Signature=")[1]


class SigV4(unittest.TestCase):
    def test_encoding_and_dates(self):
        self.assertEqual(s3.uri_encode("test$file.text", False), "test%24file.text")
        self.assertEqual(s3.uri_encode("a b/c", False), "a%20b/c")
        self.assertEqual(s3.uri_encode("a/b", True), "a%2Fb")
        self.assertEqual(s3.amz_date(T2013), "20130524T000000Z")
        self.assertEqual(s3.canonical_query("Param2=value2&Param1=value1"), "Param1=value1&Param2=value2")
        self.assertEqual(s3.canonical_query("lifecycle"), "lifecycle=")

    def test_s3_get_object(self):
        h, creq = s3.sign("GET", "https://examplebucket.s3.amazonaws.com/test.txt", [("Range", "bytes=0-9")], EMPTY, S3_ID, S3_SECRET,
                          "us-east-1", "s3", T2013)
        self.assertEqual(creq, "GET\n/test.txt\n\nhost:examplebucket.s3.amazonaws.com\nrange:bytes=0-9\nx-amz-content-sha256:%s\n"
                               "x-amz-date:20130524T000000Z\n\nhost;range;x-amz-content-sha256;x-amz-date\n%s" % (EMPTY, EMPTY))
        self.assertEqual(sig(h), "f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41")

    def test_s3_put_object(self):
        payload = "44ce7dd67c959e0d3524ffac1771dfbba87d2b6b4b4e99e42034a8b803f8b072"   # SHA-256 of "Welcome to Amazon S3."
        h, _ = s3.sign("PUT", "https://examplebucket.s3.amazonaws.com/test%24file.text",
                       [("Date", "Fri, 24 May 2013 00:00:00 GMT"), ("x-amz-storage-class", "REDUCED_REDUNDANCY")], payload, S3_ID, S3_SECRET,
                       "us-east-1", "s3", T2013)
        self.assertEqual(sig(h), "98ad721746da40c64f1a55b78f14c238d841ea1380cd77a1b5971af0ece108bd")

    def test_s3_lifecycle_and_list(self):
        h, _ = s3.sign("GET", "https://examplebucket.s3.amazonaws.com/?lifecycle", [], EMPTY, S3_ID, S3_SECRET, "us-east-1", "s3", T2013)
        self.assertEqual(sig(h), "fea454ca298b7da1c68078a5d1bdbfbbe0d65c699e0f91ac7a200a0136783543")
        h, _ = s3.sign("GET", "https://examplebucket.s3.amazonaws.com/?max-keys=2&prefix=J", [], EMPTY, S3_ID, S3_SECRET, "us-east-1", "s3", T2013)
        self.assertEqual(sig(h), "34b48302e7b5fa45bde8084f4b7868a86f0a534bc59db6670ed5711ef69dc6f7")

    def test_s3_presigned_url(self):
        url = s3.presign("GET", "https://examplebucket.s3.amazonaws.com/test.txt", S3_ID, S3_SECRET, "us-east-1", "s3", T2013, 86400)
        self.assertTrue(url.endswith("&X-Amz-Signature=aeeed9bbccd4d02ee5c0109b86d86835f995330da4c265957d157751f604d404"), url)

    def test_suite(self):
        h, _ = s3.sign("GET", "https://example.amazonaws.com/", [], EMPTY, SUITE_ID, SUITE_SECRET, "us-east-1", "service", T2015,
                       content_sha_header=False)
        self.assertEqual(dict(h)["Authorization"], "AWS4-HMAC-SHA256 Credential=AKIDEXAMPLE/20150830/us-east-1/service/aws4_request, "
                         "SignedHeaders=host;x-amz-date, Signature=5fa00fa31553b73ebf1942676e86291e8372ff2a2260956d9b8aae1d763fbf31")
        h, _ = s3.sign("GET", "https://example.amazonaws.com/?Param2=value2&Param1=value1", [], EMPTY, SUITE_ID, SUITE_SECRET, "us-east-1",
                       "service", T2015, content_sha_header=False)
        self.assertEqual(sig(h), "b97d918cfa904a5beff61c982a1b6f458b799221646efd99d3219ec94cdf2500")
        h, _ = s3.sign("POST", "https://example.amazonaws.com/", [], EMPTY, SUITE_ID, SUITE_SECRET, "us-east-1", "service", T2015,
                       content_sha_header=False)
        self.assertEqual(sig(h), "5da7c1a2acd57cee7505fc6676e4e544621c30862966e37dddb68e92efbe5d6b")


class Settings(unittest.TestCase):
    def setUp(self):
        self.saved = dict(os.environ)
        for k in ("AWS_ACCESS_KEY_ID", "AWS_SECRET_ACCESS_KEY", "AWS_SESSION_TOKEN", "AWS_REGION", "OKAY_S3_REGION", "OKAY_S3_BUCKET",
                  "OKAY_S3_ENDPOINT"):
            os.environ.pop(k, None)

    def tearDown(self):
        os.environ.clear()
        os.environ.update(self.saved)

    def test_not_ready_without_keys(self):
        # The repository's config/backend.json has no AWS values: nothing is set up, so the publishers copy nothing.
        self.assertEqual(s3.main(["ready"]), 1)
        os.environ.update(AWS_ACCESS_KEY_ID="AKIDMADEUP", AWS_SECRET_ACCESS_KEY="made-up")
        self.assertEqual(s3.main(["ready"]), 1)   # keys but no region or bucket
        os.environ.update(OKAY_S3_REGION="eu-west-1", OKAY_S3_BUCKET="okay-public")
        self.assertEqual(s3.main(["ready"]), 0)

    def test_address(self):
        os.environ.update(OKAY_S3_REGION="eu-west-1", OKAY_S3_BUCKET="okay-public")
        st = s3.settings()
        self.assertEqual(s3.object_url(st, "releases/v2.9/a b.txt"), "https://okay-public.s3.eu-west-1.amazonaws.com/releases/v2.9/a%20b.txt")
        os.environ["OKAY_S3_ENDPOINT"] = "http://127.0.0.1:9/"
        self.assertEqual(s3.object_url(s3.settings(), "releases/x"), "http://127.0.0.1:9/okay-public/releases/x")


if __name__ == "__main__":
    unittest.main()
