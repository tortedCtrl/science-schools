import gzip
import tempfile
import unittest
from pathlib import Path

from export_openalex_russian import (
    SANDBOX_MONTHLY_QUERY_LIMIT,
    build_query,
    finish_part,
    get_or_start_job,
    make_job_config,
    open_part,
    retain_russian_authorships,
    validate_release_id,
    validate_table_id,
)


class ExportOpenAlexRussianTests(unittest.TestCase):
    def test_query_selects_works_with_russian_affiliations(self):
        query = build_query("bigquery-public-data.openalex.works")

        self.assertIn("UNNEST(work.authorships)", query)
        self.assertIn("institution.country_code = @country_code", query)
        self.assertIn("work.primary_topic AS primary_topic", query)
        self.assertNotIn("TO_JSON_STRING(work)", query)

    def test_sandbox_limit_is_one_tib(self):
        self.assertEqual(SANDBOX_MONTHLY_QUERY_LIMIT, 1_099_511_627_776)

    def test_dry_run_omits_maximum_bytes_billed(self):
        class FakeBigQuery:
            class ScalarQueryParameter:
                def __init__(self, *args):
                    self.args = args

            class QueryJobConfig:
                def __init__(self, **kwargs):
                    self.__dict__.update(kwargs)

        dry_run_config = make_job_config(FakeBigQuery, dry_run=True)
        export_config = make_job_config(FakeBigQuery)

        self.assertFalse(hasattr(dry_run_config, "maximum_bytes_billed"))
        self.assertEqual(
            export_config.maximum_bytes_billed,
            SANDBOX_MONTHLY_QUERY_LIMIT,
        )

    def test_expired_checkpoint_does_not_rerun_full_scan(self):
        class MissingJob(Exception):
            pass

        class Client:
            def get_job(self, job_id, location):
                raise MissingJob()

            def query(self, *args, **kwargs):
                raise AssertionError(
                    "expired sandbox query must not be rerun automatically"
                )

        with tempfile.TemporaryDirectory() as directory:
            state_path = Path(directory) / "state.json"
            state_path.write_text("{}", encoding="utf-8")
            state = {"job_id": "expired", "submitted": True}

            with self.assertRaisesRegex(RuntimeError, "not rerun"):
                get_or_start_job(
                    Client(),
                    object(),
                    MissingJob,
                    state,
                    state_path,
                    "SELECT 1",
                    "US",
                )

    def test_filter_keeps_only_russian_authors_and_institutions(self):
        work = {
            "id": "https://openalex.org/W1",
            "authorships": [
                {
                    "author": {"id": "https://openalex.org/A1"},
                    "institutions": [
                        {"id": "I1", "country_code": "US"},
                        {"id": "I2", "country_code": "RU"},
                    ],
                },
                {
                    "author": {"id": "https://openalex.org/A2"},
                    "institutions": [{"id": "I3", "country_code": "US"}],
                },
            ],
        }

        result = retain_russian_authorships(work)

        self.assertEqual(len(result["authorships"]), 1)
        self.assertEqual(
            result["authorships"][0]["institutions"],
            [{"id": "I2", "country_code": "RU"}],
        )
        self.assertEqual(len(work["authorships"]), 2)

    def test_filter_rejects_work_without_russian_affiliation(self):
        work = {
            "authorships": [
                {
                    "author": {"id": "A1"},
                    "institutions": [{"country_code": "US"}],
                }
            ]
        }

        self.assertIsNone(retain_russian_authorships(work))

    def test_table_id_rejects_sql_fragments(self):
        with self.assertRaises(ValueError):
            validate_table_id("openalex.works` WHERE TRUE --")

    def test_release_id_rejects_path_traversal(self):
        with self.assertRaises(ValueError):
            validate_release_id("../outside")

    def test_part_writer_creates_gzip_jsonl(self):
        with tempfile.TemporaryDirectory() as directory:
            temporary = Path(directory) / "part.gz.tmp"
            destination = Path(directory) / "part_00000.gz"
            raw_file, text = open_part(temporary)
            text.write('{"id":"W1"}\n')
            finish_part(raw_file, text, temporary, destination)

            with gzip.open(destination, "rt", encoding="utf-8") as file:
                self.assertEqual(file.read(), '{"id":"W1"}\n')


if __name__ == "__main__":
    unittest.main()
