# Jolt splits the bodies of a tree in the middle of the room they take, not by their count, and walks its trees with arrays of a fixed size that only an
# assert looks after, so where the bodies lie decides how deep a tree gets. A tree of an ordinary level is never deep. From depth 12 on every split halves
# the count (the triangles of a mesh from 40 on), so the rest of the tree is as deep as the logarithm of what is left: the bodies of a world, the parts of
# a level and the triangles of a mesh stay far inside the arrays
# Runs in the source directory of Jolt, a second run changes nothing
function(change file old new)
    file(READ ${file} text)
    string(FIND "${text}" "${new}" done)

    if(done EQUAL -1)
        string(FIND "${text}" "${old}" place)

        if(place EQUAL -1)
            message(FATAL_ERROR "${file} of Jolt changed, look at cmake/jolt-trees.cmake again")
        endif()

        string(REPLACE "${old}" "${new}" text "${text}")
        file(WRITE ${file} "${text}")
    endif()
endfunction()

# The four parts of a node by their count, like Jolt itself does where it finds no middle
set(halves [==[
				if (top < 12)
					PARTITION
				else
				{
					int half = (high - low) / 2;
					new_stack.mSplit[0] = low;
					new_stack.mSplit[1] = low + half / 2;
					new_stack.mSplit[2] = low + half;
					new_stack.mSplit[3] = low + half + (high - low - half) / 2;
					new_stack.mSplit[4] = high;
				}
]==])

set(bodies "sPartition4(ioNodeIDs, centers, low, high, new_stack.mSplit);")
string(REPLACE "PARTITION" "${bodies}" halves_of_bodies "${halves}")
change(Jolt/Physics/Collision/BroadPhase/QuadTree.cpp "				${bodies}\n" "${halves_of_bodies}")

set(parts "sPartition4(body_idx, bounds, low, high, new_stack.mSplit);")
string(REPLACE "PARTITION" "${parts}" halves_of_parts "${halves}")
change(Jolt/Physics/Collision/Shape/StaticCompoundShape.cpp "				${parts}\n" "${halves_of_parts}")

# A mesh has two children at a node here and four later, so its limit is higher
change(Jolt/AABBTree/AABBTreeBuilder.h "BuildInternal(const TriangleSplitter::Range &inTriangles);" "BuildInternal(const TriangleSplitter::Range &inTriangles, uint inDepth = 0);")
change(Jolt/AABBTree/AABBTreeBuilder.cpp "BuildInternal(const TriangleSplitter::Range &inTriangles)\n" "BuildInternal(const TriangleSplitter::Range &inTriangles, uint inDepth)\n")
change(Jolt/AABBTree/AABBTreeBuilder.cpp "if (!mTriangleSplitter.Split(inTriangles, left, right))" "if (inDepth >= 40 || !mTriangleSplitter.Split(inTriangles, left, right))")
change(Jolt/AABBTree/AABBTreeBuilder.cpp "BuildInternal(left);" "BuildInternal(left, inDepth + 1);")
change(Jolt/AABBTree/AABBTreeBuilder.cpp "BuildInternal(right);" "BuildInternal(right, inDepth + 1);")

# The builder of convex shapes walks the faces a point sees with an array of a fixed size too, this one grows
change(Jolt/Geometry/ConvexHullBuilder.cpp "	StackEntry stack[cMaxEdgeLength];\n" "	Array<StackEntry> stack(cMaxEdgeLength);\n")
change(Jolt/Geometry/ConvexHullBuilder.cpp "						JPH_ASSERT(cur_stack_pos < cMaxEdgeLength);\n" "						if (cur_stack_pos >= int(stack.size()))
							stack.resize(2 * stack.size());\n")
