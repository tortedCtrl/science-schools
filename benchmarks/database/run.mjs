import pg from 'pg';
import neo4j from 'neo4j-driver';
import assert from 'node:assert/strict';
import {writeFileSync} from 'node:fs';

const n = Number(process.env.VERTICES ?? 10000), seed = Number(process.env.SEED ?? 42);
assert(Number.isInteger(n) && n >= 100 && n <= 200000, 'VERTICES: 100..200000');
assert(Number.isInteger(seed) && seed >= 1 && seed <= 4294967295, 'SEED: 1..4294967295');
const local = process.env.LOCAL_TEST === '1', cap = 3000;
const db = new pg.Client({host:local?'127.0.0.1':'pg',user:'postgres',database:'postgres'});
const driver = neo4j.driver(local?'bolt://127.0.0.1:7687':'bolt://neo:7687',undefined,{disableLosslessIntegers:true});
const session = driver.session({database:'neo4j'});
const sql = async (q,args) => (await db.query(q,args)).rows;
const cy = async (q,args) => (await session.run(q,args)).records;
let state = seed;
function random() {
  state ^= state << 13; state ^= state >>> 17; state ^= state << 5;
  return Math.floor((state >>> 0) * n / 4294967296);
}

async function load() {
  assert.equal((await cy('MATCH (a) RETURN a LIMIT 1')).length,0,'Neo4j must be empty');
  await sql(`CREATE TABLE authors(id integer primary key);
    CREATE TABLE coauthorship_edges(source_author_id integer references authors,
      target_author_id integer references authors, weight integer not null,
      check(source_author_id < target_author_id), unique(source_author_id,target_author_id));
    CREATE INDEX edge_target ON coauthorship_edges(target_author_id)`);
  await cy('CREATE CONSTRAINT author_id FOR (a:Author) REQUIRE a.id IS UNIQUE');
  await cy('CALL db.awaitIndexes(120)');
  await sql('INSERT INTO authors SELECT generate_series(0,$1::int)',[n-1]);
  for(let i=0;i<n;i+=5000)
    await cy('UNWIND range($lo,$hi) AS id CREATE (:Author {id:id})',
      {lo:neo4j.int(i),hi:neo4j.int(Math.min(i+4999,n-1))});
  const seen = new Set();
  let rows = [];
  async function flush() {
    await sql('INSERT INTO coauthorship_edges SELECT a,b,1 FROM unnest($1::int[],$2::int[]) AS e(a,b)',
      [rows.map(r=>r[0]),rows.map(r=>r[1])]);
    await cy(`UNWIND $rows AS r MATCH (a:Author {id:r[0]}) MATCH (b:Author {id:r[1]})
      CREATE (a)-[:COAUTHOR {weight:1}]->(b)`,{rows:rows.map(([a,b])=>[neo4j.int(a),neo4j.int(b)])});
    rows=[];
  }
  for(let i=0;i<n;i++) {
    for(let j=0;j<12;j++) {
      const t=random(), a=Math.min(i,t), b=Math.max(i,t), key=a*n+b;
      if(a===b || seen.has(key)) continue;
      seen.add(key); rows.push([a,b]);
      if(rows.length===5000) await flush();
    }
    if((i+1)%10000===0) console.log('Loaded vertices',i+1,'/',n);
  }
  if(rows.length) await flush();
  await sql('ANALYZE authors'); await sql('ANALYZE coauthorship_edges');
  const counts = (await sql('SELECT (SELECT count(*) FROM authors)::int AS v, count(*)::int AS e FROM coauthorship_edges'))[0];
  assert.deepEqual(counts,{v:n,e:seen.size});
  assert.equal((await cy('MATCH (a:Author) RETURN count(a)'))[0].get(0),n);
  assert.equal((await cy('MATCH ()-[r:COAUTHOR]->() RETURN count(r)'))[0].get(0),seen.size);
  console.log('Verified vertices',n,'edges',seen.size,'seed',seed);
  return seen.size;
}

// Same layer order and limit as GraphRepository in both projects.
const queries = {
  PostgreSQL: async (layer,seen,remaining) => (await sql(`
    SELECT neighbor FROM unnest($1::integer[]) WITH ORDINALITY AS f(id,position)
    CROSS JOIN LATERAL (
      SELECT target_author_id AS neighbor FROM coauthorship_edges WHERE source_author_id=f.id
      UNION ALL SELECT source_author_id FROM coauthorship_edges WHERE target_author_id=f.id
    ) edges WHERE neighbor <> ALL($2::integer[])
    GROUP BY neighbor ORDER BY MIN(f.position),neighbor LIMIT $3`,[layer,seen,remaining])).map(r=>r.neighbor),
  Neo4j: async (layer,seen,remaining) => (await cy(`
    UNWIND range(0,size($layer)-1) AS pos WITH pos,$layer[pos] AS parent
    MATCH (:Author {id:parent})-[:COAUTHOR]-(b:Author)
    WHERE NOT b.id IN $seen RETURN b.id AS neighbor,min(pos) AS firstParent
    ORDER BY firstParent,neighbor LIMIT $remaining`,
    {layer:layer.map(x=>neo4j.int(x)),seen:seen.map(x=>neo4j.int(x)),remaining:neo4j.int(remaining)})).map(r=>r.get(0))
};
async function bfs(name,root,depth) {
  const start=performance.now();
  let layer=[root], ids=[root];
  for(let i=0;i<depth && layer.length && ids.length<cap;i++) {
    layer=await queries[name](layer,ids,cap-ids.length);
    ids.push(...layer);
  }
  return {ids,ms:performance.now()-start};
}
async function run() {
  await db.connect();
  const edges=await load();
  const roots=new Set();
  while(roots.size<50) roots.add(random());
  const output=['vertices,edges,seed,cap,depth,root,found,postgres_ms,neo4j_ms'];
  for(const depth of [1,2,3]) {
    const times={PostgreSQL:[],Neo4j:[]};
    let capped=0;
    for(let i=-10;i<50;i++) {
      const root=i<0?random():[...roots][i];
      const result={};
      for(const name of (i%2?['Neo4j','PostgreSQL']:['PostgreSQL','Neo4j']))
        result[name]=await bfs(name,root,depth);
      const ids=result.PostgreSQL.ids;
      assert.deepEqual(ids,result.Neo4j.ids,'Different BFS at root '+root+' depth '+depth);
      assert(ids.length>1 && ids.length<=cap && new Set(ids).size===ids.length);
      if(i<0) continue;
      if(ids.length===cap) capped++;
      for(const name of Object.keys(times)) times[name].push(result[name].ms);
      output.push([n,edges,seed,cap,depth,root,ids.length,result.PostgreSQL.ms,result.Neo4j.ms].join(','));
    }
    console.log('Depth',depth,'| identical IDs: 50/50 | reached cap:',capped);
    for(const [name,t] of Object.entries(times)) {
      t.sort((a,b)=>a-b);
      console.log(name,'median',((t[24]+t[25])/2).toFixed(3),'ms | p95',t[47].toFixed(3),'ms');
    }
  }
  const file=(local?'./':'/out/')+'bfs-'+n+'-'+seed+'-'+Date.now()+'.csv';
  writeFileSync(file,output.join('\n')+'\n');
  console.log('PASS',file);
}
try { await run(); } finally { await session.close(); await driver.close(); await db.end(); }
