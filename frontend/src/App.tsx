// src/App.tsx
import {
  useCallback,
  useEffect,
  useLayoutEffect,
  useMemo,
  useRef,
  useState,
} from 'react';
import * as d3 from 'd3-force';
import {
  fetchNeighborhood,
  useCommunityTopics,
  useGraph,
  type CommunityTopic,
} from './hooks/backend';
import { SummaryPanel } from './components/SummaryPanel';
import { InfoPanel } from './components/InfoPanel/InfoPanel';
import { GraphView } from './components/GraphView/GraphView';
import type { ForceGraphHandle } from './components/GraphView/GraphView.types';
import { SearchModal } from './components/SearchModal/SearchModal';
import { useHierarchicalGraph } from './hooks/useHierarchicalGraph';
import {
  DOUBLE_CLICK_MS,
  MAX_DISPLAYED_NODES,
  MAX_MULTI_OPEN_COMMUNITIES,
  TOAST_DURATION_MS,
} from './constants';
import {
  getLinkId,
  limitGraph,
  saveBlobFile,
  serializeGraphData,
} from './utils/graph';
import type {
  AlgorithmMode,
  GraphData,
  GraphNode,
} from './types';
import './App.css';

const MIN_ZOOM_SCALE = 0.35;
const MAX_ZOOM_SCALE = 4;
const INITIAL_ZOOM_SCALE = 1.2;

const AUTHOR_RADIUS = 6;
const COMMUNITY_RADIUS = AUTHOR_RADIUS * 1.5; // 9
const EMPTY_MEMBERSHIPS: ReadonlyMap<string, number[]> = new Map();
const COLLAPSED_COMMUNITIES: ReadonlySet<number> = new Set();
const EMPTY_POSITION_CACHE: ReadonlyMap<string, { x: number; y: number }> =
  new Map();

type Toast = { id: string; text: string } | null;

const isCommunityNode = (n: GraphNode): boolean =>
n?.type === 'community' || String(n?.id ?? '').startsWith('community-');

export default function App() {
  const fetchLeidenData = useGraph('leiden');
  const fetchBigClamData = useGraph('bigclam');

  const [algorithmMode, setAlgorithmMode] = useState<AlgorithmMode>('bigclam');

  const [searchName, setSearchName] = useState('');
  const [searchDepth, setSearchDepth] = useState(1);
  const [vCap, setVCap] = useState<number | ''>(MAX_DISPLAYED_NODES);
  const [loading, setLoading] = useState(false);
  const [graphStatus, setGraphStatus] = useState<
  'loading' | 'ready' | 'empty' | 'error'
  >('loading');

  const [fullGraphData, setFullGraphData] = useState<GraphData>({
    nodes: [],
    links: [],
  });
  const [topicNeighborhood, setTopicNeighborhood] = useState<GraphData | null>(
    null
  );
  const [topicNeighborhoodMemberships, setTopicNeighborhoodMemberships] =
    useState<Map<string, number[]> | null>(null);
  const [graphData, setGraphData] = useState<GraphData>({
    nodes: [],
    links: [],
  });
  const [rawGraph, setRawGraph] = useState<GraphData>({
    nodes: [],
    links: [],
  });
  const [memberships, setMemberships] = useState<Map<string, number[]>>(
    new Map()
  );

  const [highlightedNodeIds, setHighlightedNodeIds] = useState<Set<string>>(
    new Set()
  );
  const [mainSearchNodeId, setMainSearchNodeId] = useState<string | null>(null);

  const [drilldownCommunityIds, setDrilldownCommunityIds] = useState<
  number[] | null
  >(null);

  const [selectedNode, setSelectedNode] = useState<GraphNode | null>(null);
  const [leftOpen, setLeftOpen] = useState(true);
  const [rightOpen, setRightOpen] = useState(true);
  const [searchModalOpen, setSearchModalOpen] = useState(false);
  const [filtersOnlyModalOpen, setFiltersOnlyModalOpen] = useState(false);
  const [toast, setToast] = useState<Toast>(null);
  const toastTimerRef = useRef<number | null>(null);

  const selectedCommunityId =
  typeof selectedNode?.community_id === 'number'
  ? selectedNode.community_id
  : null;

  const hierarchicalGraph = useHierarchicalGraph(
    rawGraph,
    memberships,
    COLLAPSED_COMMUNITIES,
    EMPTY_POSITION_CACHE
  );

  const fetchCommunityTopics = useCommunityTopics(
    algorithmMode,
    selectedCommunityId
  );
  const displayedMemberships =
    topicNeighborhoodMemberships ??
    (algorithmMode === 'bigclam' ? memberships : EMPTY_MEMBERSHIPS);

  const viewportRef = useRef<HTMLDivElement>(null!);
  const graphRef = useRef<ForceGraphHandle | undefined>(undefined);
  const [viewportSize, setViewportSize] = useState({ w: 0, h: 0 });

  const clickTimerRef = useRef<number | null>(null);
  const pendingClickNodeRef = useRef<GraphNode | null>(null);

  const showToast = useCallback((text: string) => {
    if (toastTimerRef.current != null) {
      window.clearTimeout(toastTimerRef.current);
    }
    setToast({ id: String(Date.now()), text });
    toastTimerRef.current = window.setTimeout(() => {
      setToast(null);
      toastTimerRef.current = null;
    }, TOAST_DURATION_MS);
  }, []);

  useLayoutEffect(() => {
    const el = viewportRef.current;
    if (!el) return;
    const update = () => {
      const r = el.getBoundingClientRect();
      if (r.width <= 1 || r.height <= 1) return;
      setViewportSize({
        w: Math.max(1, Math.floor(r.width)),
                      h: Math.max(1, Math.floor(r.height)),
      });
    };
    const ro = new ResizeObserver(update);
    ro.observe(el);
    update();
    window.addEventListener('resize', update);
    return () => {
      ro.disconnect();
      window.removeEventListener('resize', update);
    };
  }, [algorithmMode]);

  const reloadLeidenGraph = useCallback(async (): Promise<GraphData> => {
    setLoading(true);
    setGraphStatus('loading');
    try {
      const data = await fetchLeidenData();
      const nodes = Array.isArray(data?.nodes) ? data.nodes : [];
      const links = Array.isArray(data?.links) ? data.links : [];
      const full = { nodes, links };
      setFullGraphData(full);
      setGraphData(full);
      setSelectedNode(null);
      setGraphStatus(full.nodes.length === 0 ? 'empty' : 'ready');
      return full;
    } catch (error) {
      console.error('Leiden graph API error:', error);
      const empty = { nodes: [], links: [] };
      setFullGraphData(empty);
      setGraphData(empty);
      setGraphStatus('error');
      return empty;
    } finally {
      setLoading(false);
    }
  }, [fetchLeidenData]);

  useEffect(() => {
    let isMounted = true;
    async function loadMode() {
      setLoading(true);
      setGraphStatus('loading');
      setTopicNeighborhood(null);
      setTopicNeighborhoodMemberships(null);
      setSelectedNode(null);
      setMainSearchNodeId(null);
      setHighlightedNodeIds(new Set());

      try {
        if (algorithmMode === 'leiden') {
          await reloadLeidenGraph();
          return;
        }
        // BigCLAM возвращает авторов и memberships, которые хук группирует.
        const { memberships: membershipMap, nodes, links } =
        await fetchBigClamData();
        if (!isMounted) return;
        setMemberships(membershipMap);
        const full = { nodes, links };
        setRawGraph(full);
        setGraphStatus(
          nodes.length === 0 || membershipMap.size === 0 ? 'empty' : 'ready'
        );
      } catch (error) {
        console.error('BigCLAM graph error:', error);
        setMemberships(new Map());
        setRawGraph({ nodes: [], links: [] });
        setGraphStatus('error');
      } finally {
        if (isMounted) setLoading(false);
      }
    }
    loadMode();
    return () => {
      isMounted = false;
    };
  }, [algorithmMode, fetchBigClamData, reloadLeidenGraph]);

  // --- Итоговые данные для отображения (с лимитом), мемоизированы ---
  const limited = useMemo(() => {
    let source: GraphData;
    if (topicNeighborhood !== null) {
      source = topicNeighborhood;
    } else if (algorithmMode === 'bigclam') {
      // Для сводки и экспорта сохраняем исходные данные об авторах.
      source = rawGraph;
    } else if (drilldownCommunityIds && drilldownCommunityIds.length > 0) {
      const wanted = new Set<string>();
      for (const [id, comms] of memberships) {
        if (drilldownCommunityIds.some((c) => comms.includes(c))) {
          wanted.add(id);
        }
      }
      const nodes = fullGraphData.nodes.filter((n) =>
      wanted.has(String(n.id))
      );
      const ids = new Set(nodes.map((n) => String(n.id)));
      const links = fullGraphData.links.filter(
        (l) => ids.has(getLinkId(l.source)) && ids.has(getLinkId(l.target))
      );
      source = { nodes, links };
    } else {
      source = graphData;
    }
    const cap = vCap === '' ? MAX_DISPLAYED_NODES : vCap;
    return limitGraph(source, Math.min(cap, MAX_DISPLAYED_NODES));
  }, [
    algorithmMode,
    topicNeighborhood,
    rawGraph,
    drilldownCommunityIds,
    memberships,
    fullGraphData,
    graphData,
    vCap,
  ]);

  const displayLimited = useMemo(() => {
    if (algorithmMode !== 'bigclam') return limited;
    const cap = vCap === '' ? MAX_DISPLAYED_NODES : vCap;
    return limitGraph(
      hierarchicalGraph,
      Math.min(cap, MAX_DISPLAYED_NODES)
    );
  }, [algorithmMode, hierarchicalGraph, limited, vCap]);

  useEffect(() => {
    if (!limited.truncated && !displayLimited.truncated) return;
    const timer = window.setTimeout(() => {
      const notices: string[] = [];
      if (limited.truncated) {
        notices.push(
          algorithmMode === 'bigclam'
            ? `Для сводки и экспорта использовано ${limited.data.nodes.length} из ${limited.total} авторов.`
            : `Граф слишком большой: показано ${limited.data.nodes.length} из ${limited.total} вершин.`
        );
      }
      if (displayLimited.truncated) {
        notices.push(
          `На графе показано ${displayLimited.data.nodes.length} из ${displayLimited.total} узлов.`
        );
      }
      showToast(notices.join(' '));
    }, 0);
    return () => window.clearTimeout(timer);
  }, [
    algorithmMode,
    displayLimited.data.nodes.length,
    displayLimited.total,
    displayLimited.truncated,
    limited.data.nodes.length,
    limited.total,
    limited.truncated,
    showToast,
  ]);

  // --- Физика ---
  useEffect(() => {
    const graph = graphRef.current;
    if (!graph) return;
    if (displayLimited.data.nodes.length === 0) return;

    const isBigclam = algorithmMode === 'bigclam';
    const nodeCount = displayLimited.data.nodes.length;

    const chargeStrength = isBigclam
    ? -Math.max(250, Math.min(900, nodeCount * 60))
    : -Math.max(80, Math.min(300, nodeCount * 3));

    const linkDistance = isBigclam
    ? Math.max(80, Math.min(160, Math.sqrt(nodeCount) * 40))
    : Math.max(40, Math.min(90, Math.sqrt(nodeCount) * 9));

    const linkStrength = isBigclam ? 0.4 : 0.2;

    graph.d3Force('charge')?.strength(chargeStrength);
    graph.d3Force('link')?.distance(linkDistance).strength(linkStrength);

    if (isBigclam) {
      graph.d3Force(
        'collide',
        d3
        .forceCollide((node: GraphNode) => {
          if (isCommunityNode(node)) return COMMUNITY_RADIUS + 6;
          return AUTHOR_RADIUS + 4;
        })
        .strength(0.7)
        .iterations(1)
      );
    } else {
      graph.d3Force('collide', null);
    }

    graph.d3Force('center')?.strength(isBigclam ? 0.06 : 0.03);

    graph.d3ReheatSimulation?.();
  }, [
    algorithmMode,
    displayLimited.data.nodes.length,
    displayLimited.data.links.length,
  ]);

  const [communityTopicsResult, setCommunityTopicsResult] = useState<{
    requestKey: string;
    topics: CommunityTopic[];
    error: string | null;
  } | null>(null);
  const communityTopicsRequestKey = `${algorithmMode}:${selectedCommunityId ?? ''}`;
  const currentCommunityTopics =
    communityTopicsResult?.requestKey === communityTopicsRequestKey
      ? communityTopicsResult
      : null;
  const communityTopics = currentCommunityTopics?.topics ?? [];
  const communityTopicsError = currentCommunityTopics?.error ?? null;
  const communityTopicsLoading =
    selectedCommunityId !== null && currentCommunityTopics === null;

  useEffect(() => {
    if (selectedCommunityId == null) {
      return;
    }
    let active = true;
    fetchCommunityTopics()
    .then((topics) => {
      if (active) {
        setCommunityTopicsResult({
          requestKey: communityTopicsRequestKey,
          topics,
          error: null,
        });
      }
    })
    .catch((error: unknown) => {
      console.error('Community topics API error:', error);
      if (active) {
        setCommunityTopicsResult({
          requestKey: communityTopicsRequestKey,
          topics: [],
          error: 'Не удалось загрузить темы научных школ.',
        });
      }
    });
    return () => {
      active = false;
    };
  }, [fetchCommunityTopics, communityTopicsRequestKey, selectedCommunityId]);

  const applyFiltersAndSearch = useCallback(async () => {
    setSearchModalOpen(false);
    setFiltersOnlyModalOpen(false);
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);

    if (algorithmMode === 'bigclam') {
      return;
    }

    const full = await reloadLeidenGraph();
    const baseLinks = full.links.filter((link) => !link.isHidden);

    if (!searchName.trim()) {
      setGraphData({ nodes: full.nodes, links: baseLinks });
      setMainSearchNodeId(null);
      setHighlightedNodeIds(new Set());
      return;
    }

    const targetNode = full.nodes.find(
      (n) =>
      String(n.name).toLowerCase().includes(searchName.toLowerCase()) ||
      String(n.id) === searchName
    );
    if (!targetNode) {
      setGraphData({ nodes: [], links: [] });
      setSelectedNode(null);
      return;
    }

    setSelectedNode(targetNode);
    setMainSearchNodeId(String(targetNode.id));
    const visited = new Set<string>([String(targetNode.id)]);
    let current = new Set<string>([String(targetNode.id)]);
    for (let depth = 0; depth < searchDepth; depth++) {
      const next = new Set<string>();
      baseLinks.forEach((link) => {
        const s = getLinkId(link.source);
        const t = getLinkId(link.target);
        if (current.has(s) && !visited.has(t)) {
          visited.add(t);
          next.add(t);
        }
        if (current.has(t) && !visited.has(s)) {
          visited.add(s);
          next.add(s);
        }
      });
      if (!next.size) break;
      current = next;
    }
    const filteredLinks = baseLinks.filter((link) => {
      const s = getLinkId(link.source);
      const t = getLinkId(link.target);
      return visited.has(s) && visited.has(t);
    });
    const filteredNodes = full.nodes.filter((n) => visited.has(String(n.id)));
    setGraphData({ nodes: filteredNodes, links: filteredLinks });
    setHighlightedNodeIds(new Set([String(targetNode.id)]));
  }, [
    algorithmMode,
    reloadLeidenGraph,
    searchName,
    searchDepth,
  ]);

  const handleTopicAuthorChoose = async (authorId: number) => {
    const cap = vCap === '' ? MAX_DISPLAYED_NODES : vCap;
    if (!Number.isInteger(cap) || cap < 1 || cap > 1000) {
      showToast('Лимит вершин должен быть от 1 до 1000.');
      return;
    }

    setSearchModalOpen(false);
    setFiltersOnlyModalOpen(false);
    setLoading(true);
    setGraphStatus('loading');
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setMainSearchNodeId(null);
    setHighlightedNodeIds(new Set());
    try {
      const result = await fetchNeighborhood(
        algorithmMode,
        authorId,
        searchDepth,
        cap
      );
      const neighborhood = { nodes: result.nodes, links: result.links };
      setTopicNeighborhood(neighborhood);
      setTopicNeighborhoodMemberships(result.memberships);
      setSelectedNode(
        result.nodes.find((node) => String(node.id) === String(authorId)) ?? null
      );
      setMainSearchNodeId(String(authorId));
      setHighlightedNodeIds(new Set([String(authorId)]));
      setGraphStatus(result.nodes.length > 0 ? 'ready' : 'empty');
      setRightOpen(true);
    } catch (error) {
      console.error('Topic author neighborhood API error:', error);
      setGraphStatus('error');
      showToast('Не удалось показать окружение автора.');
    } finally {
      setLoading(false);
    }
  };

  const switchAlgorithmMode = (mode: AlgorithmMode) => {
    if (mode === algorithmMode) return;
    setAlgorithmMode(mode);
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setHighlightedNodeIds(new Set());
    setMainSearchNodeId(null);
    setDrilldownCommunityIds(null);
    setGraphData({ nodes: [], links: [] });
    setFullGraphData({ nodes: [], links: [] });
    setRawGraph({ nodes: [], links: [] });
    setMemberships(new Map());
  };

  const onNodeClick = (node: GraphNode) => {
    if (clickTimerRef.current != null) {
      window.clearTimeout(clickTimerRef.current);
      clickTimerRef.current = null;
    }
    pendingClickNodeRef.current = node;
    clickTimerRef.current = window.setTimeout(() => {
      clickTimerRef.current = null;
      const n = pendingClickNodeRef.current;
      pendingClickNodeRef.current = null;
      if (n) handleSingleClick(n);
    }, DOUBLE_CLICK_MS);
  };

  const handleSingleClick = (node: GraphNode) => {
    setSelectedNode(node);
    setRightOpen(true);
  };

  const onNodeDoubleClick = (node: GraphNode) => {
    if (clickTimerRef.current != null) {
      window.clearTimeout(clickTimerRef.current);
      clickTimerRef.current = null;
    }
    pendingClickNodeRef.current = null;
    handleDoubleClick(node);
  };

  const handleDoubleClick = (node: GraphNode) => {
    if (algorithmMode !== 'bigclam') return;
    if (!isCommunityNode(node)) return;

    const communityId = Number(String(node.id).replace('community-', ''));
    if (!Number.isFinite(communityId)) return;

    let ids: number[] = [];
    if (highlightedNodeIds.size > 0) {
      for (const id of highlightedNodeIds) {
        if (String(id).startsWith('community-')) {
          const cid = Number(String(id).replace('community-', ''));
          if (Number.isFinite(cid)) ids.push(cid);
        }
      }
    }
    if (!ids.length) ids = [communityId];
    ids = ids.slice(0, MAX_MULTI_OPEN_COMMUNITIES);

    setDrilldownCommunityIds(ids);
    setAlgorithmMode('leiden');
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setHighlightedNodeIds(new Set());
    setMainSearchNodeId(null);
  };

  const onNodeRightClick = (node: GraphNode) => {
    if (algorithmMode !== 'bigclam') return;
    if (!isCommunityNode(node)) return;
    if (!node?.id) return;
    setHighlightedNodeIds((prev) => {
      const next = new Set(prev);
      const id = String(node.id);
      if (next.has(id)) next.delete(id);
      else next.add(id);
      return next;
    });
  };

  const onBackgroundClick = () => {
    if (clickTimerRef.current != null) {
      window.clearTimeout(clickTimerRef.current);
      clickTimerRef.current = null;
    }
    pendingClickNodeRef.current = null;
    setSelectedNode(null);
  };

  const backToCommunities = () => {
    setDrilldownCommunityIds(null);
    setAlgorithmMode('bigclam');
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setHighlightedNodeIds(new Set());
    setMainSearchNodeId(null);
  };

  const downloadGraph = async () => {
    try {
      const graphFile = new Blob(
        [
          JSON.stringify(
            serializeGraphData(
              limited.data,
              algorithmMode,
              displayedMemberships
            ),
            null,
            2
          ),
        ],
        { type: 'application/json' }
      );
      const date = new Date().toISOString().slice(0, 10);
      const name = `graph-${algorithmMode}-${date}.json`;
      await saveBlobFile(graphFile, name);
    } catch (error) {
      console.error('Graph download API error:', error);
      showToast('Не удалось скачать JSON графа с сервера.');
    }
  };

  const zoomDoneRef = useRef(false);
  useEffect(() => {
    if (graphStatus === 'loading') {
      zoomDoneRef.current = false;
      return;
    }
    if (graphStatus !== 'ready' || zoomDoneRef.current) return;
    const graph = graphRef.current;
    if (!graph) return;
    const timer = window.setTimeout(() => {
      graph.zoom(INITIAL_ZOOM_SCALE, 400);
      zoomDoneRef.current = true;
    }, 600);
    return () => window.clearTimeout(timer);
  }, [graphStatus, algorithmMode]);

  const nodeCanvasObject = (
    node: GraphNode,
    ctx: CanvasRenderingContext2D,
    scale: number
  ) => {
    const isCommunity = isCommunityNode(node) && algorithmMode === 'bigclam';
    const baseRadius = isCommunity ? COMMUNITY_RADIUS : AUTHOR_RADIUS;
    const x = node.x ?? 0;
    const y = node.y ?? 0;
    const highlighted = highlightedNodeIds.has(String(node.id));
    const isMain =
    mainSearchNodeId != null && String(node.id) === mainSearchNodeId;

    ctx.beginPath();
    ctx.arc(x, y, baseRadius, 0, 2 * Math.PI);
    if (isCommunity) {
      ctx.fillStyle = '#eb2f96';
    } else if (algorithmMode === 'leiden' && node.community_id != null) {
      ctx.fillStyle = `hsl(${(node.community_id * 137.508) % 360} 70% 55%)`;
    } else {
      ctx.fillStyle = node.type === 'project' ? '#52c41a' : '#1890ff';
    }
    ctx.fill();

    if (highlighted || isMain) {
      ctx.setLineDash([4 / scale, 3 / scale]);
      ctx.strokeStyle = isMain ? '#ffd666' : '#69c0ff';
      ctx.lineWidth = Math.max(1.5, 2.5 / scale);
    } else {
      ctx.setLineDash([]);
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = Math.max(0.5, 1.5 / scale);
    }
    ctx.stroke();
    ctx.setLineDash([]);

    const label = node.name || '';
    const fontSize = Math.max(4, (isCommunity ? 10 : 12) / scale);
    if (scale >= (isCommunity ? 0.5 : 0.8) && label) {
      ctx.fillStyle = '#fff';
      ctx.font = `bold ${fontSize}px sans-serif`;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(
        label,
        x,
        y + (isCommunity ? -2 : baseRadius + 10 / scale)
      );
      if (isCommunity && node.memberCount) {
        ctx.font = `${fontSize * 0.8}px sans-serif`;
        ctx.fillText(`(${node.memberCount})`, x, y + 9 / scale);
      }
    }
  };

  return (
    <div className="app-container">
    <SummaryPanel
      key={algorithmMode}
      open={leftOpen}
      onToggle={() => setLeftOpen((v) => !v)}
      algorithm={algorithmMode}
      graphData={limited.data}
      memberships={displayedMemberships}
    />

    <div className="graph-stage">
    <div className="mode-switch">
    <button
    type="button"
    className={`mode-btn ${
      algorithmMode === 'bigclam' ? 'active' : ''
    }`}
    onClick={() => switchAlgorithmMode('bigclam')}
    >
    BigCLAM
    </button>
    <button
    type="button"
    className={`mode-btn ${
      algorithmMode === 'leiden' ? 'active' : ''
    }`}
    onClick={() => switchAlgorithmMode('leiden')}
    >
    Leiden
    </button>
    </div>

    {drilldownCommunityIds && drilldownCommunityIds.length > 0 && (
      <button
      type="button"
      className="back-to-communities-floating"
      onClick={backToCommunities}
      >
      ← Назад к сообществам
      </button>
    )}

    <GraphView
    key={`graph-${algorithmMode}-${
      drilldownCommunityIds?.join(',') ?? 'none'
    }`}
    graphData={displayLimited.data}
    viewportSize={viewportSize}
    viewportRef={viewportRef}
    graphRef={graphRef}
    minZoom={MIN_ZOOM_SCALE}
    maxZoom={MAX_ZOOM_SCALE}
    nodeCanvasObject={nodeCanvasObject}
    onNodeClick={(node: GraphNode) => {
      if (
        pendingClickNodeRef.current &&
        pendingClickNodeRef.current.id === node.id
      ) {
        onNodeDoubleClick(node);
      } else {
        onNodeClick(node);
      }
    }}
    onNodeRightClick={onNodeRightClick}
    onBackgroundClick={onBackgroundClick}
    linkColor={algorithmMode === 'bigclam'
      ? () => 'rgba(255,255,255,0.45)'
      : () => 'rgba(255,255,255,0.3)'}
    linkWidth={
      algorithmMode === 'bigclam'
  ? () => 1.5
  : () => 1
    }
    linkDirectionalParticles={() => 0}
    />

    {loading && (
      <div className="graph-status graph-status-loading">
      Сервер обрабатывает данные…
      </div>
    )}
    {!loading && graphStatus === 'error' && (
      <div className="graph-status graph-status-error">
      Сервер не запущен или API недоступен
      </div>
    )}
    {!loading && graphStatus === 'empty' && (
      <div className="graph-status graph-status-empty">
      {algorithmMode === 'bigclam'
        ? 'Результаты BigCLAM ещё не рассчитаны или отсутствуют'
    : 'Данные отсутствуют или ещё обрабатываются сервером'}
    </div>
    )}
    </div>

    <InfoPanel
    selectedNode={selectedNode}
    rightOpen={rightOpen}
    onToggleRight={() => setRightOpen((v) => !v)}
    showCommunityTopics={selectedCommunityId !== null}
    communityTopics={communityTopics}
    communityTopicsLoading={communityTopicsLoading}
    communityTopicsError={communityTopicsError}
    onOpenFilters={() => setFiltersOnlyModalOpen(true)}
    onDownloadGraph={downloadGraph}
    downloadDisabled={
      displayLimited.data.nodes.length === 0
    }
    backToCommunitiesVisible={Boolean(
      drilldownCommunityIds && drilldownCommunityIds.length > 0
    )}
    onBackToCommunities={backToCommunities}
    />

    <SearchModal
    open={searchModalOpen || filtersOnlyModalOpen}
    onClose={() => {
      setSearchModalOpen(false);
      setFiltersOnlyModalOpen(false);
    }}
    searchName={searchName}
    setSearchName={setSearchName}
    searchDepth={searchDepth}
    setSearchDepth={setSearchDepth}
    vCap={vCap}
    setVCap={setVCap}
    onApply={applyFiltersAndSearch}
    loading={loading}
    algorithmMode={algorithmMode}
    onTopicAuthorChoose={handleTopicAuthorChoose}
    />

    {toast && (
      <div className="toast" role="status">
      {toast.text}
      </div>
    )}
    </div>
  );
}
