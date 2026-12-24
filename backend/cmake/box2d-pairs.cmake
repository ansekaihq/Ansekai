# A world of the code has a limit of pairs (src/plugins/physics2d.cpp). Box2D asks its filter about a pair last, so past the limit it still looked at
# every two bodies that are near each other, thousands on one spot are millions of looks in a step. This asks before the look with no shapes at all:
# a filter that says no then ends the search, the pairs are the same as without it.
# Runs in the source directory of Box2D, a second run changes nothing
set(file src/broad_phase.c)
set(old [==[	b2QueryPairContext* queryContext = context;
	b2BroadPhase* broadPhase = &queryContext->world->broadPhase;
]==])
set(new [==[	b2QueryPairContext* queryContext = context;
	b2BroadPhase* broadPhase = &queryContext->world->broadPhase;

	if ( queryContext->world->customFilterFcn != NULL &&
		 queryContext->world->customFilterFcn( b2_nullShapeId, b2_nullShapeId, queryContext->world->customFilterContext ) == false )
	{
		return false;
	}
]==])

file(READ ${file} text)
string(FIND "${text}" "${new}" done)
if(done EQUAL -1)
    string(FIND "${text}" "${old}" place)
    if(place EQUAL -1)
        message(FATAL_ERROR "the pair search of Box2D changed, look at cmake/box2d-pairs.cmake again")
    endif()
    string(REPLACE "${old}" "${new}" text "${text}")
    file(WRITE ${file} "${text}")
endif()
