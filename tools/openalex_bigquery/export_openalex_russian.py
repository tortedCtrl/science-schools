#!/usr/bin/env python3
"""Export Russian-affiliated OpenAlex works using the BigQuery sandbox."""

from __future__ import annotations

import argparse
import gzip
import io
import json
import os
import re
import sys
import uuid
from datetime import date
from pathlib import Path
from typing import Any


TABLE_ID = re.compile(r"^[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+){1,2}$")
RELEASE_ID = re.compile(r"^[A-Za-z0-9_-]+$")
DEFAULT_SOURCE_TABLE = "subugoe-collaborative.openalex.works"
SANDBOX_MONTHLY_QUERY_LIMIT = 1 << 40
ROWS_PER_FILE = 100_000
QUERY_VERSION = 1


def validate_table_id(table_id: str) -> str:
    if not TABLE_ID.fullmatch(table_id):
        raise ValueError(f"invalid BigQuery table ID: {table_id}")
    return table_id


def validate_release_id(release_id: str) -> str:
    if not RELEASE_ID.fullmatch(release_id):
        raise ValueError("release ID may contain only letters, digits, '_' and '-'")
    return release_id


def build_query(source_table: str) -> str:
    source_table = validate_table_id(source_table)
    return f"""
SELECT
  work.id AS work_id,
  TO_JSON_STRING(STRUCT(
    work.id AS id,
    work.title AS title,
    work.publication_year AS publication_year,
    work.updated_date AS updated_date,
    work.primary_topic AS primary_topic,
    work.topics AS topics,
    ARRAY(
      SELECT AS STRUCT
        authorship.author AS author,
        ARRAY(
          SELECT AS STRUCT institution.display_name, institution.country_code
          FROM UNNEST(authorship.institutions) AS institution
          WHERE institution.country_code = @country_code
        ) AS institutions
      FROM UNNEST(work.authorships) AS authorship
      WHERE EXISTS (
        SELECT 1
        FROM UNNEST(authorship.institutions) AS institution
        WHERE institution.country_code = @country_code
      )
    ) AS authorships
  )) AS work_json
FROM `{source_table}` AS work
WHERE EXISTS (
  SELECT 1
  FROM UNNEST(work.authorships) AS authorship
  CROSS JOIN UNNEST(authorship.institutions) AS institution
  WHERE institution.country_code = @country_code
)
ORDER BY work.id
""".strip()


def retain_russian_authorships(work: dict[str, Any]) -> dict[str, Any] | None:
    authorships = work.get("authorships")
    if not isinstance(authorships, list):
        return None

    russian_authorships = []
    for authorship in authorships:
        if not isinstance(authorship, dict):
            continue
        institutions = authorship.get("institutions")
        if not isinstance(institutions, list):
            continue
        russian_institutions = [
            institution
            for institution in institutions
            if isinstance(institution, dict)
            and institution.get("country_code") == "RU"
        ]
        if russian_institutions:
            retained = dict(authorship)
            retained["institutions"] = russian_institutions
            russian_authorships.append(retained)

    if not russian_authorships:
        return None

    filtered_work = dict(work)
    filtered_work["authorships"] = russian_authorships
    return filtered_work


def load_bigquery():
    try:
        from google.cloud import bigquery
        from google.api_core.exceptions import NotFound
    except ImportError as error:
        raise RuntimeError(
            "install the standalone dependencies with "
            "`python -m pip install -r "
            "tools/openalex_bigquery/requirements.txt`"
        ) from error
    return bigquery, NotFound


def make_job_config(bigquery, *, dry_run: bool = False):
    job_config = bigquery.QueryJobConfig(
        query_parameters=[
            bigquery.ScalarQueryParameter("country_code", "STRING", "RU")
        ],
        dry_run=dry_run,
        use_query_cache=False,
    )
    if not dry_run:
        job_config.maximum_bytes_billed = SANDBOX_MONTHLY_QUERY_LIMIT
    return job_config


def estimate(args: argparse.Namespace) -> int:
    bigquery, _ = load_bigquery()
    client = bigquery.Client(project=args.project)
    job = client.query(
        build_query(args.source_table),
        job_config=make_job_config(bigquery, dry_run=True),
        location=args.location,
    )
    print(f"Estimated bytes scanned: {job.total_bytes_processed:,}")
    print(f"Sandbox monthly query limit: {SANDBOX_MONTHLY_QUERY_LIMIT:,} bytes")
    if job.total_bytes_processed > SANDBOX_MONTHLY_QUERY_LIMIT:
        print(
            "Estimate exceeds the sandbox monthly limit; export will not run.",
            file=sys.stderr,
        )
        return 2
    print("Dry run only. Use the export command to execute the query.")
    return 0


def save_state(path: Path, state: dict[str, Any]) -> None:
    temporary = path.with_suffix(path.suffix + ".tmp")
    with temporary.open("w", encoding="utf-8") as file:
        json.dump(state, file, ensure_ascii=False)
        file.flush()
        os.fsync(file.fileno())
    os.replace(temporary, path)


def open_part(path: Path):
    raw_file = path.open("wb")
    compressed = gzip.GzipFile(fileobj=raw_file, mode="wb")
    text = io.TextIOWrapper(compressed, encoding="utf-8", newline="\n")
    return raw_file, text


def finish_part(raw_file, text, temporary: Path, destination: Path) -> None:
    text.close()
    raw_file.flush()
    os.fsync(raw_file.fileno())
    raw_file.close()
    os.replace(temporary, destination)


def get_or_start_job(client, bigquery, not_found, state, state_path, query, location):
    job_id = state["job_id"]
    try:
        job = client.get_job(job_id, location=location)
    except not_found:
        if state["submitted"]:
            raise RuntimeError(
                "the saved BigQuery job or its temporary results expired; "
                "the query was not rerun to avoid another full-table scan. "
                "Use a new --release-id only if you accept a fresh scan."
            )
        config = make_job_config(bigquery)
        job = client.query(
            query,
            job_config=config,
            job_id=job_id,
            location=location,
        )
    state["submitted"] = True
    save_state(state_path, state)
    return job


def export(args: argparse.Namespace) -> int:
    bigquery, not_found = load_bigquery()
    source_table = validate_table_id(args.source_table)
    release_id = validate_release_id(args.release_id)
    client = bigquery.Client(project=args.project)
    output_dir = Path(args.output_dir).expanduser().resolve() / release_id
    output_dir.mkdir(parents=True, exist_ok=True)
    state_path = output_dir / ".export-state.json"
    query = build_query(source_table)

    if state_path.exists():
        state = json.loads(state_path.read_text(encoding="utf-8"))
        if (
            state.get("source_table") != source_table
            or state.get("release_id") != release_id
            or state.get("query_version") != QUERY_VERSION
        ):
            raise RuntimeError(
                "export checkpoint does not match this query/source; "
                "choose a new --release-id to start over"
            )
        if state.get("complete"):
            print(f"Export already complete: {output_dir}")
            return 0
    else:
        unexpected = [
            path.name
            for path in output_dir.iterdir()
            if path.name.startswith("part_") or path.name.startswith(".part_")
        ]
        if unexpected:
            raise RuntimeError(
                f"output has partial files but no checkpoint: {output_dir}"
            )
        state = {
            "source_table": source_table,
            "release_id": release_id,
            "query_version": QUERY_VERSION,
            "job_id": f"openalex_ru_{uuid.uuid4().hex}",
            "submitted": False,
            "row_offset": 0,
            "rows": 0,
            "next_part": 0,
            "complete": False,
        }
        save_state(state_path, state)

    job = get_or_start_job(
        client, bigquery, not_found, state, state_path, query, args.location
    )
    if job.error_result:
        raise RuntimeError(f"BigQuery query failed: {job.error_result}")
    try:
        rows = job.result(
            page_size=args.page_size,
            start_index=int(state["row_offset"]),
        )
    except not_found as error:
        raise RuntimeError(
            "the saved BigQuery query results expired; the query was not rerun "
            "to avoid another full-table scan. Use a new --release-id only if "
            "you accept a fresh scan."
        ) from error
    if rows.total_rows is not None:
        state["query_rows"] = rows.total_rows
        state["bytes_processed"] = job.total_bytes_processed
        save_state(state_path, state)

    part_number = int(state["next_part"])
    temporary = output_dir / f".part_{part_number:05d}.gz.tmp"
    destination = output_dir / f"part_{part_number:05d}.gz"
    temporary.unlink(missing_ok=True)
    destination.unlink(missing_ok=True)

    raw_file = None
    text = None
    rows_in_part = 0
    exported_rows = 0

    def commit_part() -> None:
        nonlocal raw_file, text, rows_in_part, part_number, destination, temporary
        if raw_file is None or text is None:
            return
        finish_part(raw_file, text, temporary, destination)
        part_number += 1
        state["next_part"] = part_number
        state["row_offset"] += rows_in_part
        state["rows"] += rows_in_part
        save_state(state_path, state)
        raw_file = None
        text = None
        rows_in_part = 0
        temporary = output_dir / f".part_{part_number:05d}.gz.tmp"
        destination = output_dir / f"part_{part_number:05d}.gz"

    try:
        for row in rows:
            work = json.loads(row.work_json)
            filtered = retain_russian_authorships(work)
            if filtered is None:
                raise ValueError(
                    f"BigQuery returned a work without a Russian authorship: "
                    f"{row.work_id}"
                )
            if raw_file is None:
                raw_file, text = open_part(temporary)
            text.write(json.dumps(filtered, ensure_ascii=False, separators=(",", ":")))
            text.write("\n")
            rows_in_part += 1
            exported_rows += 1
            if rows_in_part >= args.rows_per_file:
                commit_part()
    except Exception:
        if text is not None:
            text.close()
        if raw_file is not None and not raw_file.closed:
            raw_file.close()
        raise

    commit_part()
    state["complete"] = True
    save_state(state_path, state)
    print(
        json.dumps(
            {
                "event": "bigquery_sandbox_export_finished",
                "job_id": job.job_id,
                "directory": str(output_dir),
                "rows_exported_this_run": exported_rows,
                "rows_total": state["rows"],
                "query_rows": state.get("query_rows"),
                "bytes_processed": state.get("bytes_processed"),
                "files": state["next_part"],
            }
        )
    )
    return 0


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    estimate_parser = subparsers.add_parser(
        "estimate", help="dry-run the read-only query and check the 1 TiB cap"
    )
    estimate_parser.add_argument("--project", required=True, help="sandbox GCP project")
    estimate_parser.add_argument(
        "--source-table", default=DEFAULT_SOURCE_TABLE, help="source works table"
    )
    estimate_parser.add_argument("--location", default="US")
    estimate_parser.set_defaults(func=estimate)

    export_parser = subparsers.add_parser(
        "export",
        help="run a sandbox query and resume downloading its temporary results",
    )
    export_parser.add_argument("--project", required=True, help="sandbox GCP project")
    export_parser.add_argument(
        "--source-table", default=DEFAULT_SOURCE_TABLE, help="source works table"
    )
    export_parser.add_argument("--output-dir", required=True, type=Path)
    export_parser.add_argument(
        "--release-id", default=f"russian-bigquery-{date.today().isoformat()}"
    )
    export_parser.add_argument("--rows-per-file", type=int, default=ROWS_PER_FILE)
    export_parser.add_argument("--page-size", type=int, default=10_000)
    export_parser.add_argument("--location", default="US")
    export_parser.set_defaults(func=export)
    return parser


def main() -> int:
    args = make_parser().parse_args()
    if args.command == "export" and (
        args.rows_per_file < 1 or args.page_size < 1
    ):
        print("--rows-per-file and --page-size must be positive", file=sys.stderr)
        return 2
    try:
        return args.func(args)
    except Exception as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
