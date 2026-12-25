# A body that moves far in a step looks for what is in its way (src/solver.c), and nothing ends that look. This asks the filter of the world at the start of
# each look, with no first shape: a filter that says no then ends the search, and the body moves on like one that isn't fast. The filter isn't asked about
# the two shapes there any more, our worlds only count new pairs in it (src/plugins/physics2d.cpp) and a look is none.
# Runs in the source directory of Box2D, a second run changes nothing
set(file src/solver.c)
set(old_start [==[	b2Shape* fastShape = continuousContext->fastShape;
	b2BodySim* fastBodySim = continuousContext->fastBodySim;

	// Skip same shape
]==])
set(new_start [==[	b2Shape* fastShape = continuousContext->fastShape;
	b2BodySim* fastBodySim = continuousContext->fastBodySim;

	if ( continuousContext->world->customFilterFcn != NULL )
	{
		b2ShapeId fastId = { fastShape->id + 1, continuousContext->world->worldId, fastShape->generation };
		if ( continuousContext->world->customFilterFcn( b2_nullShapeId, fastId, continuousContext->world->customFilterContext ) == false )
		{
			return false;
		}
	}

	// Skip same shape
]==])
set(old_question [==[	// Custom user filtering
	b2CustomFilterFcn* customFilterFcn = world->customFilterFcn;
	if ( customFilterFcn != NULL )
	{
		b2ShapeId idA = { shape->id + 1, world->worldId, shape->generation };
		b2ShapeId idB = { fastShape->id + 1, world->worldId, fastShape->generation };
		canCollide = customFilterFcn( idA, idB, world->customFilterContext );
		if ( canCollide == false )
		{
			return true;
		}
	}

]==])

file(READ ${file} text)
string(FIND "${text}" "${new_start}" done)
if(done EQUAL -1)
    string(FIND "${text}" "${old_start}" start)
    string(FIND "${text}" "${old_question}" question)
    if(start EQUAL -1 OR question EQUAL -1)
        message(FATAL_ERROR "the search for hits of Box2D changed, look at cmake/box2d-hits.cmake again")
    endif()
    string(REPLACE "${old_start}" "${new_start}" text "${text}")
    string(REPLACE "${old_question}" "" text "${text}")
    file(WRITE ${file} "${text}")
endif()
