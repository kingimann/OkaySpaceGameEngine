using UnityEngine;

// Spinner: turns around Y and bobs up and down.
// Public fields and [SerializeField] private fields are settings you can change in the Inspector.
public class Spinner : MonoBehaviour
{
    [Header("Turning")]
    [Range(0, 360)]
    public float degreesPerSecond = 90f;

    [Header("Bobbing")]
    [SerializeField] private float bobHeight = 0.5f;
    [SerializeField] private float bobSpeed = 2f;

    private Vector3 start;
    private float time;

    // A property: the height above the start, worked out when it is read.
    public float Height => Mathf.Sin(time * bobSpeed) * bobHeight;

    void Start()
    {
        start = transform.position;
        Debug.Log($"{gameObject.name} starts spinning at {degreesPerSecond} degrees a second");
    }

    void Update()
    {
        time += Time.deltaTime;
        transform.Rotate(0, degreesPerSecond * Time.deltaTime, 0);
        transform.position = start + Vector3.up * Height;
    }
}
