// The members of CSysColiManager that the walks and the lists use, for test_collision_far.cpp: included once
// in the namespace of the game's own functions and once in the one of the edited functions.
struct CSysColiManager {
    CollisionsEntry ** collisionsEntriesTail;
    GrindPathEntry ** grindPathEntriesTail;
    ObjectCollisionEntry ** objectCollisionEntryListTail;
    CollisionQuery ** queriesTail;
    CollisionsEntry * collisionsEntries;
    GrindPathEntry * grindPathEntries;
    ObjectCollisionEntry * objectCollisionEntryList;
    CollisionQuery * queries;
    void ** colliderSphereQueriesEnd;
    void ** colliderCylinderQueriesEnd;
    void ** colliderBoxQueriesEnd;
    void * colliderSphereQueries;
    void * colliderCylinderQueries;
    void * colliderBoxQueries;
    ColiCount<12000> stageResultCnt;
    ColiCount<4800> stageGrindPathResultCnt;
    ColiCount<4800> objectResultCnt;
    ColiCount<4800> objectGrindPathResultCnt;
    StageCollisionQueryResult * stageCollisionQueryResults;
    GrindPath ** grindPathQueryResults;
    void * objectQueryResults;
    void * objectGrindPathQueryResults;
    ColiCount<4800> stageTraceCnt, grindPathTraceCnt, objectTraceCnt, objectGrindPathTraceCnt;
    ObjectGrindPathNode * objectGrindPaths;
    MGLTRANSFORMVERTICES transform;
    D3DVECTOR4 * stageCollisionVertices;

    void reset();
    void registerStageCollisions(CollisionsEntry * ent);
    void registerStageGrindPath(GrindPathEntry * ent);
    void registerObjectCollisions(ObjectCollisionEntry * ent);
    void addQuery(CollisionQuery * query, int objectId);
    void RunQueries();
    void CollectObjectTriangles(CollisionQuery * query, ObjectModelNode * node, UINT collisionId, UINT objectNumber);
    void QueryObjects();
    void TestQueryPairs();
    void calledDuringExec();
    BOOL AxisBoxesOverlap(AABB * boundsA, AABB * boundsB);
    void TriangleBounds(AABB * out, D3DVECTOR * a, D3DVECTOR * b, D3DVECTOR * c);
};
