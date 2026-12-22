using System.Collections.Generic;
using CitizenFX.Core;
using Vimp.Runtime;

namespace CitizenFX.Core.Native
{
    public static partial class API
    {
        public static int CreateColshapeCircle(float x, float y, float radius) => Get<int>("CreateColshapeCircle", x, y, radius);
        public static int CreateColshapeCuboid(float x, float y, float z, float width, float depth, float height) => Get<int>("CreateColshapeCuboid", x, y, z, width, depth, height);
        public static int CreateColshapeCylinder(float x, float y, float z, float radius, float height) => Get<int>("CreateColshapeCylinder", x, y, z, radius, height);
        public static int CreateColshapePolygon(float minZ, float maxZ, object points) => Get<int>("CreateColshapePolygon", minZ, maxZ, points);
        public static int CreateColshapeRectangle(float x, float y, float z, float width, float depth, float heading) => Get<int>("CreateColshapeRectangle", x, y, z, width, depth, heading);
        public static int CreateColshapeSphere(float x, float y, float z, float radius) => Get<int>("CreateColshapeSphere", x, y, z, radius);
        public static void DeleteColshape(int colShapeId) => Run("DeleteColshape", colShapeId);
        public static bool DoesColshapeExist(int colShapeId) => Get<bool>("DoesColshapeExist", colShapeId);
        public static bool IsColshapeCircle(int colShapeId) => Get<bool>("IsColshapeCircle", colShapeId);
        public static bool IsColshapeCuboid(int colShapeId) => Get<bool>("IsColshapeCuboid", colShapeId);
        public static bool IsColshapeCylinder(int colShapeId) => Get<bool>("IsColshapeCylinder", colShapeId);
        public static bool IsColshapePolygon(int colShapeId) => Get<bool>("IsColshapePolygon", colShapeId);
        public static bool IsColshapeRectangle(int colShapeId) => Get<bool>("IsColshapeRectangle", colShapeId);
        public static bool IsColshapeSphere(int colShapeId) => Get<bool>("IsColshapeSphere", colShapeId);
        public static bool IsPointInsideColshape(int colShapeId, float x, float y, float z) => Get<bool>("IsPointInsideColshape", colShapeId, x, y, z);
        public static void SetColshapeEntityType(int colShapeId, int entityType, bool value) => Run("SetColshapeEntityType", colShapeId, entityType, value);
        public static bool IsColshapeEntityTypeSet(int colShapeId, int entityType) => Get<bool>("IsColshapeEntityTypeSet", colShapeId, entityType);
        public static object GetEntitiesInRadius(float x, float y, float z, float radius, int entityType, bool sortByDistance, object models) =>
            Get<object>("GetEntitiesInRadius", x, y, z, radius, entityType, sortByDistance, models);

        private static bool ColshapeData(string name, int colShapeId, float[] data)
        {
            List<object> r = Resource.Current.Call(name, colShapeId);
            for (int i = 0; i < data.Length; i++) data[i] = r.Count > i + 1 ? (float)Conv.To(r[i + 1], typeof(float)) : 0f;
            return r.Count > 0 && (bool)Conv.To(r[0], typeof(bool));
        }

        public static bool GetColshapeCircleData(int colShapeId, ref float x, ref float y, ref float radius)
        {
            var d = new float[3];
            bool found = ColshapeData("GetColshapeCircleData", colShapeId, d);
            (x, y, radius) = (d[0], d[1], d[2]);
            return found;
        }

        public static bool GetColshapeCuboidData(int colShapeId, ref float x, ref float y, ref float z, ref float width, ref float depth, ref float height)
        {
            var d = new float[6];
            bool found = ColshapeData("GetColshapeCuboidData", colShapeId, d);
            (x, y, z, width, depth, height) = (d[0], d[1], d[2], d[3], d[4], d[5]);
            return found;
        }

        public static bool GetColshapeCylinderData(int colShapeId, ref float x, ref float y, ref float z, ref float radius, ref float height)
        {
            var d = new float[5];
            bool found = ColshapeData("GetColshapeCylinderData", colShapeId, d);
            (x, y, z, radius, height) = (d[0], d[1], d[2], d[3], d[4]);
            return found;
        }

        public static bool GetColshapePolygonData(int colShapeId, ref float minZ, ref float maxZ)
        {
            var d = new float[2];
            bool found = ColshapeData("GetColshapePolygonData", colShapeId, d);
            (minZ, maxZ) = (d[0], d[1]);
            return found;
        }

        public static bool GetColshapeRectangleData(int colShapeId, ref float x, ref float y, ref float z, ref float width, ref float depth, ref float heading)
        {
            var d = new float[6];
            bool found = ColshapeData("GetColshapeRectangleData", colShapeId, d);
            (x, y, z, width, depth, heading) = (d[0], d[1], d[2], d[3], d[4], d[5]);
            return found;
        }

        public static bool GetColshapeSphereData(int colShapeId, ref float x, ref float y, ref float z, ref float radius)
        {
            var d = new float[4];
            bool found = ColshapeData("GetColshapeSphereData", colShapeId, d);
            (x, y, z, radius) = (d[0], d[1], d[2], d[3]);
            return found;
        }
    }
}
